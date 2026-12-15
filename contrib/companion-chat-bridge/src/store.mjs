// Characters DB access for the bridge. Every write that adds history is guarded by the
// binding epoch still existing, so a release or `forget` during a model call drops it.
import mysql from "mysql2/promise";

export async function createStore(config) {
    const pool = mysql.createPool({
        ...(config.db.socket ? { socketPath: config.db.socket } : { host: config.db.host, port: config.db.port }),
        user: config.db.user, password: config.db.password, database: config.db.database,
        connectionLimit: config.concurrency + 2, charset: "utf8mb4", supportBigNumbers: true, bigNumberStrings: true,
        dateStrings: true, namedPlaceholders: false,
    });
    const q = async (sql, args = []) => (await pool.query(sql, args))[0];
    return {
        // Pending rows, oldest first, grouped by scene by the caller.
        pending: (limit) => q("SELECT id,scene,seq,generation,memory_epoch FROM legends_companion_chat WHERE state=0 ORDER BY id LIMIT ?", [limit]),
        async claim(scene) {
            const result = await q("UPDATE legends_companion_chat SET state=1,claimed_at=NOW(3) WHERE scene=? AND state=0", [scene]);
            if (!result.affectedRows) return [];
            return q("SELECT * FROM legends_companion_chat WHERE scene=? AND state=1 ORDER BY seq", [scene]);
        },
        // False when the row is gone (timed out, released, forgotten).
        async reply(id, text, tokens) {
            const result = await q("UPDATE legends_companion_chat SET state=2,reply=?,tokens=? WHERE id=? AND state=1", [text, tokens, id]);
            return result.affectedRows > 0;
        },
        decline: (id) => q("UPDATE legends_companion_chat SET state=3 WHERE id=? AND state=1", [id]),
        async owner(generation, epoch) {
            const rows = await q("SELECT owner_guid FROM legends_companion_binding WHERE generation=? AND memory_epoch=?", [generation, epoch]);
            return rows[0]?.owner_guid ?? null;
        },
        async persona(bot) {
            const rows = await q("SELECT card,edited FROM legends_companion_persona WHERE bot_guid=?", [bot]);
            return rows[0] ?? null;
        },
        // Never overwrites a card that exists (edited or not); a missing pool row means no card.
        async savePersona(bot, card, seed) {
            await q("INSERT IGNORE INTO legends_companion_persona (bot_guid,card,seed) SELECT bot_guid,?,? FROM legends_companion_pool WHERE bot_guid=?",
                [card, seed, bot]);
        },
        async history(generation, epoch) {
            const [summary] = await q("SELECT journey,personal,journal_id,line_id,compactions FROM legends_companion_chat_summary WHERE generation=? AND memory_epoch=?",
                [generation, epoch]);
            const journal = await q("SELECT id,occurred_at,place,kind,text FROM legends_companion_journal WHERE generation=? AND memory_epoch=? AND id>? ORDER BY id",
                [generation, epoch, summary?.journal_id ?? 0]);
            const lines = await q("SELECT id,created_at,place,speaker_guid,speaker_name,owner_speaking,channel,private,text,reply FROM legends_companion_chat_line " +
                "WHERE generation=? AND memory_epoch=? AND id>? ORDER BY id", [generation, epoch, summary?.line_id ?? 0]);
            return { summary: summary ?? null, journal, lines };
        },
        // Replace the summary and drop the rows it now covers, in one transaction, only if the epoch still exists.
        async compact(generation, epoch, summary, journalId, lineId) {
            const conn = await pool.getConnection();
            try {
                await conn.beginTransaction();
                // Reading the binding row here also locks it against `forget` until this commits.
                const [written] = await conn.query("INSERT INTO legends_companion_chat_summary (generation,memory_epoch,journey,personal,journal_id,line_id,compactions) " +
                    "SELECT generation,memory_epoch,?,?,?,?,1 FROM legends_companion_binding WHERE generation=? AND memory_epoch=? " +
                    "ON DUPLICATE KEY UPDATE journey=VALUES(journey),personal=VALUES(personal)," +
                    "journal_id=GREATEST(journal_id,VALUES(journal_id)),line_id=GREATEST(line_id,VALUES(line_id)),compactions=compactions+1",
                    [summary.journey, summary.personal, journalId, lineId, generation, epoch]);
                if (!written.affectedRows) {
                    await conn.rollback();
                    return false;
                }
                await conn.query("DELETE FROM legends_companion_journal WHERE generation=? AND memory_epoch=? AND id<=?", [generation, epoch, journalId]);
                await conn.query("DELETE FROM legends_companion_chat_line WHERE generation=? AND memory_epoch=? AND id<=?", [generation, epoch, lineId]);
                await conn.commit();
                return true;
            } catch (error) {
                await conn.rollback().catch(() => {});
                throw error;
            } finally {
                conn.release();
            }
        },
        // Ask the world for realm facts while answering chat row `chatId` (only while it is claimed).
        // Waits up to `timeoutMs`; null when the row is gone or no answer came in time.
        async lookup(chatId, kind, query, timeoutMs, pollMs = 100) {
            const inserted = await q("INSERT INTO legends_companion_lookup (chat_id,kind,query) SELECT id,?,? FROM legends_companion_chat " +
                "WHERE id=? AND state=1", [kind, query, chatId]);
            if (!inserted.affectedRows) return null;
            const id = inserted.insertId;
            const until = Date.now() + timeoutMs;
            try {
                while (Date.now() < until) {
                    await new Promise((resolve) => setTimeout(resolve, pollMs));
                    const [found] = await q("SELECT state,result FROM legends_companion_lookup WHERE id=?", [id]);
                    if (!found) return null;
                    if (Number(found.state) !== 0) return { state: Number(found.state), result: found.result ?? "" };
                }
                return null;
            } finally {
                await q("DELETE FROM legends_companion_lookup WHERE id=?", [id]).catch(() => {});
            }
        },
        close: () => pool.end(),
    };
}
