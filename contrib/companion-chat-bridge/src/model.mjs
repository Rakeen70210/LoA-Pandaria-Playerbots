// The model, through pi's ModelRuntime only: no agent session, tools, extensions, skills,
// context files or session files. Credentials live in the bridge's own agent directory.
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
        // `reasoning`: a thinking level, "off", or undefined for the configured level. With adaptive
        // thinking, maxTokens covers the thinking as well as the answer.
        async complete(systemPrompt, text, { maxTokens, timeoutMs, reasoning } = {}) {
            const signal = timeoutMs ? AbortSignal.timeout(timeoutMs) : undefined;
            const level = reasoning === undefined ? config.reasoning : reasoning;
            const message = await runtime.completeSimple(model, { systemPrompt, messages: [{ role: "user", content: text, timestamp: Date.now() }] },
                { reasoning: level === "off" ? undefined : level, maxTokens, signal, cacheRetention: config.cacheRetention, maxRetries: 1 });
            if (message.stopReason === "error" || message.stopReason === "aborted")
                throw new Error(message.errorMessage || message.stopReason);
            const reply = message.content.filter((block) => block.type === "text").map((block) => block.text).join("");
            return { text: reply, usage: message.usage, stopReason: message.stopReason };
        },
    };
}
