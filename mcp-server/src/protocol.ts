import { readFileSync } from "node:fs";
import { z } from "zod";

export const buildId="M5.6-p0-20261226.3";

export const protocol = z.object({
  protocol_version: z.literal(1),
  pipe_name: z.string().regex(/^[a-zA-Z0-9_-]+$/u),
  max_request_bytes: z.number().int().positive(),
  max_response_bytes: z.number().int().positive(),
  encoding: z.literal("UTF-8"),
  frame_delimiter: z.literal("LF")
}).parse(JSON.parse(readFileSync(new URL("../protocol.json", import.meta.url), "utf8")));

export const objectId = z.number().int().min(0).max(0xfffffffe);
export const revision = z.number().int().min(0).max(Number.MAX_SAFE_INTEGER);
export const identifier = z.string().min(1).max(128)
  .refine(value => Buffer.byteLength(value, "utf8") <= 128, "Identifiers must fit in 128 UTF-8 bytes.");
export const sessionId = identifier.describe("Opaque string. Copy the complete session_id in JSON double quotes.");
export const playerId = identifier.describe("Copy the exact current player_id, never session_id. SP returns an observer-… string. Recover via session(brief=true).");

export const responseSchema = z.object({
  protocol_version: z.literal(protocol.protocol_version),
  request_id: z.string().nullable(),
  status: z.string().min(1),
  session_id: z.string().nullable(),
  player_id: z.string().nullable(),
  country_id: objectId.nullable(),
  game_date: z.string().nullable(),
  revision,
  data: z.record(z.unknown())
});

export type Response = z.infer<typeof responseSchema>;

// Older Lite bridges expose mode only. Missing or conflicting evidence can
// never authorize a command, even if a peer advertises mp_supported=true.
export function multiplayer(reply: Pick<Response, "status" | "data">): boolean {
  const d = reply.data;
  return reply.status === "multiplayer_unsupported" || d.mode === "multiplayer" || d.is_multiplayer === true ||
    d.lifecycle_state === "multiplayer_unsupported" || d.wake_reason === "multiplayer_unsupported";
}

export function singleplayer(reply: Pick<Response, "status" | "data">): boolean {
  const d = reply.data;
  return reply.status === "ok" && !multiplayer(reply) &&
    (d.mode === "singleplayer" || (d.mode === undefined && d.is_multiplayer === false)) &&
    (d.is_multiplayer === undefined || d.is_multiplayer === false);
}

export interface RequestArguments {
  sessionId?: string;
  playerId?: string;
  parameters?: Record<string, unknown>;
  changesState?: boolean;
  operationId?: string;
  signal: AbortSignal;
  deadline?: number;
  // Local cancellation check after waiting for the queue and pipe connection.
  beforeSend?: () => void;
}
