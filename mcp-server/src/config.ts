import { readFileSync } from "node:fs";

export interface Settings {
  toolMode?:"compact"|"full";
  requestTimeoutMs: number;
  reconnectIntervalMs: number;
  maxReconnectIntervalMs: number;
  logEnabled: boolean;
}

const configFile = new URL("../../config/stellaris_ai_player.ini", import.meta.url);

export function readSettings(): Settings {
  const entries = new Map<string, string>();
  let source = "";
  try {
    source = readFileSync(configFile, "utf8");
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code !== "ENOENT") {
      console.error(`stellaris-ai-player: cannot read configuration (${String(error)})`);
    }
  }

  let section = "";
  for (const line of source.replace(/^\uFEFF/, "").split(/\r?\n/u)) {
    const text = line.split(/[;#]/u, 1)[0].trim();
    if (text.startsWith("[") && text.endsWith("]")) {
      section = text.slice(1, -1).trim();
    } else {
      const equals = text.indexOf("=");
      if (equals >= 0) entries.set(`${section}.${text.slice(0, equals).trim()}`, text.slice(equals + 1).trim());
    }
  }

  const integer = (key: string, fallback: number, min: number, max: number) => {
    const raw = entries.get(key);
    if (!raw || !/^\d+$/u.test(raw)) return fallback;
    const value = Number(raw);
    return value >= min && value <= max ? value : fallback;
  };
  const reconnectIntervalMs = integer("connection.reconnect_interval_ms", 1000, 100, 30000);
  return {
    toolMode:(process.env.STELLARIS_AI_TOOL_MODE??entries.get("mcp.tool_mode"))?.trim().toLowerCase()==="full"?"full":"compact",
    requestTimeoutMs: integer("connection.request_timeout_ms", 10000, 1000, 30000),
    reconnectIntervalMs,
    maxReconnectIntervalMs: Math.max(reconnectIntervalMs,
      integer("connection.max_reconnect_interval_ms", 5000, 100, 60000)),
    logEnabled: entries.get("log.enabled") !== "false"
  };
}
