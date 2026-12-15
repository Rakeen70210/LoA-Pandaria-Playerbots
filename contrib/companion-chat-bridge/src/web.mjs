// Web lookups, used only when the realm's own data did not answer and the companion is unsure.
// One call of its own to Anthropic's server-side web search tool, so search results never enter
// the companion's prompt or history: the companion only gets a short note back. pi's model
// runtime has no server-side tools, so this request is made here, with pi's credential.

export const WEB_SYSTEM = "You look up facts about World of Warcraft: Mists of Pandaria, patch 5.4.8. MoP Classic sources are close; " +
    "ignore retail and every later expansion. Search, then reply with at most three short plain sentences that answer the question, " +
    "with names, places and numbers. If the sources disagree, say so briefly. If they do not settle it, reply: not found.";

// A Claude sign-in token is only accepted for requests that look like Claude Code's; pi sends
// the same for its own calls with such a token.
const CLAUDE_CODE = "You are Claude Code, Anthropic's official CLI for Claude.";

// Cost of a call from the model's catalogue rates (per million tokens), with the higher tier
// above its input threshold, plus the per-search fee.
export function webCost(rates, usage, searches, searchCost) {
    const promptTokens = usage.input + usage.cacheRead + usage.cacheWrite;
    const tier = (rates?.tiers ?? []).filter((t) => promptTokens > t.inputTokensAbove).pop() ?? rates ?? {};
    return (usage.input * (tier.input ?? 0) + usage.output * (tier.output ?? 0) + usage.cacheRead * (tier.cacheRead ?? 0) +
        usage.cacheWrite * (tier.cacheWrite ?? 0)) / 1e6 + searches * searchCost;
}

export function createWebSearch({ model, config, fetchImpl = fetch }) {
    return {
        async lookup(query, { signal } = {}) {
            if (model.info.provider !== "anthropic") throw new Error("web lookups need the anthropic provider");
            const auth = await model.auth();
            const key = auth.apiKey;
            if (!key) throw new Error("no credential for web lookups");
            const signIn = key.includes("sk-ant-oat");
            const headers = { "content-type": "application/json", "anthropic-version": "2023-06-01", ...(auth.headers ?? {}) };
            if (signIn)
                Object.assign(headers, { authorization: `Bearer ${key}`, "anthropic-beta": "claude-code-20250219,oauth-2025-04-20",
                    "user-agent": config.web.userAgent, "x-app": "cli" });
            else
                headers["x-api-key"] = key;
            const body = {
                model: model.info.id,
                max_tokens: 1500,
                system: [...(signIn ? [{ type: "text", text: CLAUDE_CODE }] : []), { type: "text", text: WEB_SYSTEM }],
                messages: [{ role: "user", content: query }],
                tools: [{ type: "web_search_20260209", name: "web_search", max_uses: config.web.maxUses, allowed_callers: ["direct"],
                    ...(config.web.domains.length ? { allowed_domains: config.web.domains } : {}) }],
            };
            const base = String(auth.baseUrl || model.info.baseUrl).replace(/\/+$/, "");
            const response = await fetchImpl(`${base.endsWith("/v1") ? base : `${base}/v1`}/messages`,
                { method: "POST", headers, body: JSON.stringify(body), signal });
            if (!response.ok) throw new Error(`web lookup failed: HTTP ${response.status}`);
            const out = await response.json();
            const note = (out.content ?? []).filter((b) => b.type === "text").map((b) => b.text).join("").replace(/\s+/g, " ").trim();
            const u = out.usage ?? {};
            const searches = u.server_tool_use?.web_search_requests ?? 0;
            const usage = { input: u.input_tokens ?? 0, output: u.output_tokens ?? 0, cacheRead: u.cache_read_input_tokens ?? 0,
                cacheWrite: u.cache_creation_input_tokens ?? 0 };
            usage.cost = { total: webCost(model.info.cost, usage, searches, config.web.searchCost) };
            return { note: note || "not found", usage, searches };
        },
    };
}
