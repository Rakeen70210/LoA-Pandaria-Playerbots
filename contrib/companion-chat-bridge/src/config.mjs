// Settings from the environment. The database password is read from a file, never from the environment itself.
import { readFileSync } from "node:fs";

export function loadConfig(env = process.env) {
    const number = (name, fallback) => {
        const value = env[name];
        return value === undefined || value === "" ? fallback : Number(value);
    };
    const passwordFile = env.LOA_CHAT_DB_PASSWORD_FILE;
    return {
        db: {
            socket: env.LOA_CHAT_DB_SOCKET || "",
            host: env.LOA_CHAT_DB_HOST || "127.0.0.1",
            port: number("LOA_CHAT_DB_PORT", 3306),
            user: env.LOA_CHAT_DB_USER || "loa_chat",
            password: passwordFile ? readFileSync(passwordFile, "utf8").trim() : "",
            database: env.LOA_CHAT_DB_NAME || "characters",
        },
        agentDir: env.PI_CODING_AGENT_DIR || "/var/lib/loa-companion-chat/agent",
        provider: env.LOA_CHAT_PROVIDER || "anthropic",
        model: env.LOA_CHAT_MODEL || "claude-haiku-5-5",
        reasoning: env.LOA_CHAT_REASONING || "low",
        cacheRetention: env.LOA_CHAT_CACHE || "short",
        concurrency: number("LOA_CHAT_CONCURRENCY", 4),
        pollMs: number("LOA_CHAT_POLL_MS", 500),
        requestTimeoutMs: number("LOA_CHAT_REQUEST_TIMEOUT_MS", 12000),
        // Compact when the API reports this many prompt tokens for a reply; keep about keepTokens of the newest history.
        compactTokens: number("LOA_CHAT_COMPACT_TOKENS", 80000),
        keepTokens: number("LOA_CHAT_KEEP_TOKENS", 20000),
        budget: { tokens: number("LOA_CHAT_DAILY_TOKENS", 20000000), cost: number("LOA_CHAT_DAILY_COST", 5) },
        // Staging only: log message text.
        debugText: env.LOA_CHAT_DEBUG_TEXT === "1",
    };
}
