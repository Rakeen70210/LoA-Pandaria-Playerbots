// The model, through pi's ModelRuntime only: no agent session, extensions, skills, context
// files or session files. Credentials live in the bridge's own agent directory.
import { ModelRuntime } from "@earendil-works/pi-coding-agent";

export async function createModel(config, token) {
    const runtime = await ModelRuntime.create({ authPath: `${config.agentDir}/auth.json`, modelsPath: null, refreshOnCreate: false });
    // A token passed in at start (staging) is held in memory only.
    if (token) await runtime.setRuntimeApiKey(config.provider, token);
    const model = runtime.getModel(config.provider, config.model);
    if (!model) throw new Error(`model ${config.provider}/${config.model} is not in the catalogue`);
    return {
        // Wait for a renewed sign-in to be saved before exiting.
        settle: () => runtime.settleCredentialWrites(),
        // For the web lookup, which calls the provider itself (pi has no server-side search tool).
        info: { provider: config.provider, id: model.id, baseUrl: model.baseUrl, cost: model.cost },
        auth: async () => (await runtime.getAuth(model))?.auth ?? {},
        // `input`: the user text, or the whole conversation so far (after tool calls).
        // `reasoning`: a thinking level, "off", or undefined for the configured level. With adaptive
        // thinking, maxTokens covers the thinking as well as the answer.
        // `tools`: tools the model may call; `toolChoice` "none" keeps them defined but unused.
        async complete(systemPrompt, input, { maxTokens, timeoutMs, reasoning, tools, toolChoice } = {}) {
            const signal = timeoutMs ? AbortSignal.timeout(timeoutMs) : undefined;
            const level = reasoning === undefined ? config.reasoning : reasoning;
            const messages = typeof input === "string" ? [{ role: "user", content: input, timestamp: Date.now() }] : input;
            const message = await runtime.completeSimple(model, { systemPrompt, messages, ...(tools?.length ? { tools } : {}) },
                { reasoning: level === "off" ? undefined : level, maxTokens, signal, cacheRetention: config.cacheRetention, maxRetries: 1,
                    ...(tools?.length && toolChoice ? { toolChoice } : {}) });
            if (message.stopReason === "error" || message.stopReason === "aborted")
                throw new Error(message.errorMessage || message.stopReason);
            const reply = message.content.filter((block) => block.type === "text").map((block) => block.text).join("");
            const toolCalls = message.content.filter((block) => block.type === "toolCall");
            return { text: reply, toolCalls, message, usage: message.usage, stopReason: message.stopReason };
        },
    };
}
