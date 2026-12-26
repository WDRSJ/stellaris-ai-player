import type {Continuity} from "./continuity.js";
import { execFile } from "node:child_process";
import { randomUUID } from "node:crypto";
import { Socket } from "node:net";
import { win32 } from "node:path";

import type { Settings } from "./config.js";
import { buildId, protocol, responseSchema } from "./protocol.js";
import type { RequestArguments, Response } from "./protocol.js";

export class PipeError extends Error {
  constructor(readonly status: string, message: string) {
    super(message);
    this.name = "PipeError";
  }
}

// Issued only before the current native write is sent. A failed readback
// or uncertain IPC delivery must never be labelled as a rejected submission.
export class WritePreflightError extends PipeError {
  constructor(status:string,readonly reason:string,message:string){
    super(status,message);
    this.name="WritePreflightError";
  }
}

const path = `\\\\.\\pipe\\${protocol.pipe_name}`;
const maxQueued = 64;
const decoder = new TextDecoder("utf-8", { fatal: true });

interface Pending {
  id: string;
  changesState: boolean;
  resolve: (reply: Response) => void;
  reject: (error: PipeError) => void;
  cleanup: () => void;
}

// Parse only the bridge's own reply. Never use a caller-supplied PID.
export function replyProcessId(reply: Pick<Response,"session_id"|"data">): number | undefined {
  const session=/^(?:sp-)?([1-9]\d{0,9})-\d+-\d+$/u.exec(reply.session_id??"");
  const host=typeof reply.data.host_process==="string"?
    /^([1-9]\d{0,9})\.\d+$/u.exec(reply.data.host_process):null;
  const pid=Number(session?.[1]??host?.[1]);
  return pid>0&&pid<=0xffffffff&&(!session||!host||host[1]===session[1])?pid:undefined;
}

export function gameProcessPresent(signal?: AbortSignal, knownPid?: number): Promise<boolean | undefined> {
  const systemRoot = process.env.SystemRoot;
  if (!systemRoot || signal?.aborted || process.platform !== "win32") return Promise.resolve(undefined);
  const executable = win32.join(systemRoot, "System32", "tasklist.exe");
  return new Promise(resolve => {
    try {
      const child=execFile(executable, ["/FO", "CSV", "/NH"],
      { windowsHide: true, timeout: 1500, signal, maxBuffer: 4 * 1024 * 1024 }, (error, stdout, stderr) => {
        if (error || stderr.trim() || signal?.aborted) return resolve(undefined);
        let self=false,listing=false,other=false,incomplete=false;
        for (const line of stdout.replace(/^\uFEFF/u,"").split(/\r?\n/u)) {
          if (!line.trim()) continue;
          const row=/^\s*"([^"]+)","(\d+)",/u.exec(line);
          if (!row) { incomplete=true; continue; }
          const pid=Number(row[2]),image=row[1].toLowerCase();
          if (image==="stellaris.exe") return resolve(true);
          if (pid===process.pid) self=true;
          if (pid===child.pid && image==="tasklist.exe") listing=true;
          if (pid===knownPid) other=true;
        }
        // A localized warning, partial list or reused PID cannot prove exit.
        if (!self || !listing || incomplete || other) return resolve(undefined);
        if (knownPid!==undefined) {
          try { process.kill(knownPid,0); return resolve(undefined); }
          catch (e) { if ((e as NodeJS.ErrnoException).code!=="ESRCH") return resolve(undefined); }
        }
        resolve(false);
      });
    } catch { resolve(undefined); }
  });
}

async function connectionError(error: unknown): Promise<PipeError> {
  if (error instanceof PipeError) return error;
  const { code } = error as NodeJS.ErrnoException;
  if (code === "ENOENT") {
    const running = await gameProcessPresent();
    return running === false
      ? new PipeError("game_not_running", "The Stellaris process was not found and the plugin pipe is absent.")
      : new PipeError("pipe_not_available", "The plugin pipe is absent. Start Stellaris with the AI Player plugin enabled.");
  }
  if (code === "EACCES" || code === "EPERM") {
    return new PipeError("pipe_access_denied", "The plugin pipe denied access. Check the active installation's runtime and MCP entry. Access denial does not establish game exit.");
  }
  if (code === "EBUSY") return new PipeError("pipe_busy", "The plugin pipe is serving another client.");
  return new PipeError("pipe_connect_failed", `Could not open the plugin pipe${code ? ` (${code})` : ""}.`);
}

function openSocket(socket: Socket): Promise<void> {
  return new Promise((resolve, reject) => {
    const cleanup = () => {
      clearTimeout(timer);
      socket.off("connect", onConnect);
      socket.off("error", onError);
      socket.off("close", onClose);
    };
    const onConnect = () => { cleanup(); resolve(); };
    const onError = (error: Error) => { cleanup(); reject(error); };
    const onClose = () => onError(new PipeError("pipe_connection_lost", "The pipe closed while connecting."));
    const timer = setTimeout(() => onError(new PipeError("pipe_connect_timeout", "Opening the plugin pipe timed out.")), 1500);
    socket.once("connect", onConnect);
    socket.once("error", onError);
    socket.once("close", onClose);
    try {
      socket.connect(path);
    } catch (error) {
      cleanup();
      reject(error);
    }
  });
}

function beforeDeadline<T>(pending: Promise<T>, signal: AbortSignal, deadline: number): Promise<T> {
  return new Promise((resolve, reject) => {
    const onAbort = () => finish(() => reject(new PipeError("cancelled", "The MCP request was cancelled.")));
    const timer = setTimeout(() => finish(() => reject(new PipeError("request_timeout",
      "The plugin pipe was not ready before the request deadline."))), Math.max(0, deadline - performance.now()));
    function finish(done: () => void): void {
      clearTimeout(timer);
      signal.removeEventListener("abort", onAbort);
      done();
    }
    signal.addEventListener("abort", onAbort, { once: true });
    if (signal.aborted) onAbort();
    pending.then(value => finish(() => resolve(value)), error => finish(() => reject(error)));
  });
}

export class PipeClient {
  private socket?: Socket;
  private openingSocket?: Socket;
  private connecting?: Promise<Socket>;
  private pending?: Pending;
  private readonly frameBuffer = Buffer.allocUnsafe(protocol.max_response_bytes);
  private partBytes = 0;
  private retryAt = 0;
  private failure?: PipeError;
  private failureCount = 0;
  private queued = 0;
  private turn: Promise<void> = Promise.resolve();
  private stopped = false;

  constructor(private readonly settings: Settings, private readonly onLost?: () => void,readonly continuity?:Continuity) {}

  async request(method: string, args: RequestArguments): Promise<Response> {
    const deadline = Math.min(args.deadline ?? Infinity, performance.now() + this.settings.requestTimeoutMs + 750);
    args = { ...args, deadline };
    this.checkRequest(args);
    if (this.queued >= maxQueued) throw new PipeError("server_busy", "Too many requests are waiting for the plugin pipe.");
    const previous = this.turn;
    let release!: () => void;
    this.turn = new Promise<void>(resolve => { release = resolve; });
    this.queued++;

    let acquired = false;
    try {
      await beforeDeadline(previous, args.signal, deadline);
      acquired = true;
      this.checkRequest(args);
      const id = randomUUID();
      const frame = Buffer.from(`${JSON.stringify({
        protocol_version: protocol.protocol_version,
        request_id: id,build_id:buildId,
        ...this.continuity?.envelope(method),
        ...(args.changesState?{operation_id:args.operationId??randomUUID()}:{}),
        method,
        session_id: args.sessionId ?? null,
        player_id: args.playerId ?? null,
        parameters: args.parameters ?? {}
      })}\n`, "utf8");
      if (frame.length > protocol.max_request_bytes) {
        throw new PipeError("request_too_large", "The request exceeds the named pipe frame limit.");
      }

      const socket = await beforeDeadline(this.connect(), args.signal, deadline);
      this.checkRequest(args);
      args.beforeSend?.();
      const reply=await this.exchange(socket,id,frame,args,deadline-performance.now());
      this.continuity?.accept(method,reply);
      return reply;
    } finally {
      const finish = () => { this.queued--; release(); };
      // A cancelled waiter cannot release the next request ahead of the active exchange.
      if (acquired) finish();
      else void previous.then(finish);
    }
  }

  close(): void {
    this.stopped = true;
    this.openingSocket?.destroy();
    if (this.socket) this.disconnect(this.socket, new PipeError("cancelled", "The MCP server closed."));
  }

  private checkRequest({ signal, deadline }: RequestArguments): void {
    if (signal.aborted || this.stopped) throw new PipeError("cancelled", "The MCP request was cancelled.");
    if (deadline !== undefined && performance.now() >= deadline) {
      throw new PipeError("request_timeout", "The waiting time for a plugin reply elapsed.");
    }
  }

  private async connect(): Promise<Socket> {
    if (process.platform !== "win32") throw new PipeError("unsupported_platform", "The plugin pipe requires Windows.");
    if (this.socket && !this.socket.destroyed) return this.socket;
    if (this.connecting) return this.connecting;
    if (this.failure && performance.now() < this.retryAt) throw this.failure;

    const connecting = this.open();
    this.connecting = connecting;
    try {
      return await connecting;
    } finally {
      this.connecting = undefined;
    }
  }

  private async open(): Promise<Socket> {
    const socket = new Socket();
    this.openingSocket = socket;
    try {
      await openSocket(socket);
    } catch (error) {
      socket.destroy();
      const failure = await connectionError(error);
      this.backOff(failure);
      throw failure;
    } finally {
      this.openingSocket = undefined;
    }

    if (this.stopped) {
      socket.destroy();
      throw new PipeError("cancelled", "The MCP server closed.");
    }
    this.socket = socket;
    this.failure = undefined;
    this.failureCount = 0;
    this.retryAt = 0;
    socket.on("data", chunk => this.receive(socket, chunk));
    socket.on("error", () => this.disconnect(socket, new PipeError("pipe_connection_lost", "The plugin pipe disconnected.")));
    socket.on("end", () => this.disconnect(socket, new PipeError("pipe_connection_lost", "The plugin pipe ended.")));
    socket.on("close", () => this.disconnect(socket, new PipeError("pipe_connection_lost", "The plugin pipe closed.")));
    return socket;
  }

  private backOff(error: PipeError): void {
    const interval = Math.min(this.settings.maxReconnectIntervalMs,
      this.settings.reconnectIntervalMs * 2 ** Math.min(this.failureCount++, 16));
    this.retryAt = performance.now() + interval;
    this.failure = error;
  }

  private exchange(socket: Socket, id: string, frame: Buffer, args: RequestArguments, timeout: number): Promise<Response> {
    const { signal, changesState = false } = args;
    return new Promise((resolve, reject) => {
      const onAbort = () => this.disconnect(socket, new PipeError("cancelled", "The MCP request was cancelled."));
      const timer = setTimeout(() => this.disconnect(socket,
        new PipeError("request_timeout", "The plugin did not reply before the request deadline.")), timeout);
      this.pending = {
        id,
        changesState,
        resolve,
        reject,
        cleanup: () => { clearTimeout(timer); signal.removeEventListener("abort", onAbort); }
      };
      signal.addEventListener("abort", onAbort, { once: true });
      const onWriteError = () => this.disconnect(socket,
        new PipeError("pipe_connection_lost", "Writing the request to the plugin pipe failed."));
      try {
        socket.write(frame, error => { if (error) onWriteError(); });
      } catch {
        onWriteError();
      }
    });
  }

  private receive(socket: Socket, chunk: Buffer): void {
    if (socket !== this.socket) return;
    const pending = this.pending;
    const newline = chunk.indexOf(0x0a);
    const consumed = newline < 0 ? chunk.length : newline + 1;
    if (!pending || this.partBytes + consumed > protocol.max_response_bytes || consumed !== chunk.length) {
      this.disconnect(socket, new PipeError("invalid_pipe_response", "The plugin returned unexpected or oversized pipe data."));
      return;
    }

    const payloadBytes = newline < 0 ? chunk.length : newline;
    chunk.copy(this.frameBuffer, this.partBytes, 0, payloadBytes);
    this.partBytes += payloadBytes;
    if (newline < 0) return;

    let response: Response;
    try {
      response = responseSchema.parse(JSON.parse(decoder.decode(this.frameBuffer.subarray(0, this.partBytes))));
      if (response.request_id !== pending.id) throw new Error("Unexpected request ID");
    } catch {
      this.disconnect(socket, new PipeError("invalid_pipe_response", "The plugin returned an invalid or mismatched response."));
      return;
    }
    this.partBytes = 0;
    this.pending = undefined;
    pending.cleanup();
    pending.resolve(response);
  }

  private disconnect(socket: Socket, error: PipeError): void {
    if (this.socket !== socket) return;
    this.socket = undefined;
    this.partBytes = 0;
    const pending = this.pending;
    this.pending = undefined;
    this.continuity?.disconnect();
    if (!this.stopped) this.onLost?.();
    if (pending) {
      pending.cleanup();
      if (error.status === "pipe_connection_lost" || error.status === "invalid_pipe_response") this.backOff(error);
      pending.reject(pending.changesState
        ? new PipeError("outcome_unknown", `${error.message} Do not replay. Verify the session and reconcile the original order.`)
        : error);
    }
    socket.destroy();
  }
}
