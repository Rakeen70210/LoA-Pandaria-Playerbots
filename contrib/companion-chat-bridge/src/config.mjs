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
        model: env.LOA_CHAT_MODEL || "claude-sonnet-5-5",
        reasoning: env.LOA_CHAT_REASONING || "low",
        cacheRetention: env.LOA_CHAT_CACHE || "short",
        concurrency: number("LOA_CHAT_CONCURRENCY", 4),
        pollMs: number("LOA_CHAT_POLL_MS", 500),
        requestTimeoutMs: number("LOA_CHAT_REQUEST_TIMEOUT_MS", 12000),
        // Compact when the API reports this many prompt tokens for a reply; keep about keepTokens of the newest history.
        compactTokens: number("LOA_CHAT_COMPACT_TOKENS", 80000),
        keepTokens: number("LOA_CHAT_KEEP_TOKENS", 20000),
        budget: { tokens: number("LOA_CHAT_DAILY_TOKENS", 20000000), cost: number("LOA_CHAT_DAILY_COST", 5) },
        // An answer, with any lookups, must be written within the time the world gives it (context "within",
        // from LegendsBots.CompanionChat.TimeoutMs); this is only used when a row does not say.
        answerMs: number("LOA_CHAT_ANSWER_MS", 17000),
        // Realm lookups for the owner's questions, when the world offers them (LegendsBots.CompanionChat.Lookups).
        lookups: {
            enabled: env.LOA_CHAT_LOOKUPS !== "0",
            timeoutMs: number("LOA_CHAT_LOOKUP_TIMEOUT_MS", 4000),
            rounds: number("LOA_CHAT_TOOL_ROUNDS", 3),
        },
        // Web search, only after realm lookups and only when the companion is unsure; owner only.
        web: {
            enabled: env.LOA_CHAT_WEB_SEARCH !== "0",
            hourly: number("LOA_CHAT_WEB_HOURLY", 10),
            maxUses: number("LOA_CHAT_WEB_MAX_USES", 2),
            domains: (env.LOA_CHAT_WEB_DOMAINS ?? "wowhead.com,icy-veins.com,warcraft.wiki.gg,wowpedia.fandom.com")
                .split(",").map((d) => d.trim()).filter(Boolean),
            searchCost: number("LOA_CHAT_WEB_SEARCH_COST", 0.01),
            timeoutMs: number("LOA_CHAT_WEB_TIMEOUT_MS", 12000),
            // Only offered while this much of the answer's time is left.
            minRemainingMs: number("LOA_CHAT_WEB_MIN_REMAINING_MS", 9000),
            userAgent: env.LOA_CHAT_WEB_USER_AGENT || "claude-cli/2.1.322",
        },
        // Staging only: log message text.
        debugText: env.LOA_CHAT_DEBUG_TEXT === "1",
    };
}
