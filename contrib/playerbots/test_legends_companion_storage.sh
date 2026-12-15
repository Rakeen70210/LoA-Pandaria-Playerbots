#!/usr/bin/env bash
# Runs only against a new private, socket-only MySQL 8.0.29+ instance.
set -euo pipefail
umask 077
root=$(cd -- "$(dirname -- "$0")/../.." && pwd)
sql="$root/modules/mod_legends_bots/data/sql/characters"
bin=${MYSQL_BIN_DIR:-/opt/loa-mysql-8.0.46/bin}
work=$(mktemp -d /tmp/loa-companion-test.XXXXXXXX)
pid=''
cleanup() {
    if [[ -n $pid ]]; then
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT
server=("$bin/mysqld" --no-defaults --datadir="$work/data" --user="$(id -un)")
client=("${MYSQL_CLIENT:-mariadb}" --no-defaults --protocol=SOCKET --socket="$work/mysql.sock" -uroot -NB)
admin=("$bin/mysqladmin" --no-defaults --protocol=SOCKET --socket="$work/mysql.sock" -uroot)
start() {
    "${server[@]}" --socket="$work/mysql.sock" --pid-file="$work/mysql.pid" \
        --skip-networking --mysqlx=OFF --log-error="$work/mysql.log" &
    pid=$!
    for ((i=0;i<100;i++)); do
        if "${admin[@]}" ping --silent >/dev/null 2>&1; then return; fi
        kill -0 "$pid" || break
        sleep 0.1
    done
    tail -25 "$work/mysql.log" >&2
    return 1
}
query() { "${client[@]}" companion_fixture -e "$1"; }
must_fail() {
    local error=$1 statement=$2
    if query "$statement" 2>"$work/expected-error"; then
        echo "Unexpected SQL success: $statement" >&2; exit 1
    fi
    grep -q "ERROR $error " "$work/expected-error" || { tail -5 "$work/expected-error" >&2; exit 1; }
}
install_schema() {
    for migration in Companion CompanionMemory CompanionRole CompanionChat; do
        "${client[@]}" companion_fixture < "$sql/$migration/install.sql"
    done
}
# One row in each companion chat table for a binding epoch.
chat_rows() {
    query "INSERT INTO legends_companion_journal(generation,memory_epoch,kind,text) VALUES ($1,$2,2,'began');
           INSERT INTO legends_companion_seen VALUES ($1,$2,2,12);
           INSERT INTO legends_companion_chat_line(generation,memory_epoch,speaker_guid,speaker_name,owner_speaking,channel,private,text,reply)
               VALUES ($1,$2,10,'Owner',1,'whisper',1,'hi','hello');
           INSERT INTO legends_companion_chat_summary(generation,memory_epoch,journey,personal) VALUES ($1,$2,'j','p');
           INSERT INTO legends_companion_chat(scene,seq,generation,memory_epoch,bot_guid,speaker_guid,speaker_name,owner_speaking,channel,private,text,context)
               VALUES ($3,0,$1,$2,20,10,'Owner',1,'whisper',1,'hi','{}');
           INSERT INTO legends_companion_lookup(chat_id,kind,query) VALUES (LAST_INSERT_ID(),'spell','Ice Block')"
}
chat_count() {
    query 'SELECT (SELECT COUNT(*) FROM legends_companion_journal)+(SELECT COUNT(*) FROM legends_companion_seen)+
           (SELECT COUNT(*) FROM legends_companion_chat_line)+(SELECT COUNT(*) FROM legends_companion_chat_summary)+
           (SELECT COUNT(*) FROM legends_companion_chat)+(SELECT COUNT(*) FROM legends_companion_lookup)'
}
"${server[@]}" --initialize-insecure >"$work/init.log" 2>&1 || { tail -25 "$work/init.log" >&2; exit 1; }
start
"${client[@]}" -e 'CREATE DATABASE companion_fixture'
query 'CREATE TABLE characters (guid INT UNSIGNED PRIMARY KEY, account INT UNSIGNED NOT NULL, deleteDate INT UNSIGNED NULL) ENGINE=InnoDB;
       INSERT INTO characters (guid,account) VALUES (10,1),(11,2),(20,90),(21,90),(22,91);'
install_schema
query 'INSERT INTO legends_companion_pool VALUES (20),(21)'
must_fail 1452 'INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES (10,22)'
must_fail 3819 'INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES (20,20)'
for owner in 10 11; do
    (if query "INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES ($owner,20)"; then
         echo won >"$work/claim-$owner"
     else
         echo failed >"$work/claim-$owner"
     fi) 2>"$work/claim-error-$owner" &
    if [[ $owner == 10 ]]; then first=$!; else second=$!; fi
done
wait "$first" "$second"
[[ $(grep -l '^won$' "$work/claim-10" "$work/claim-11" | wc -l) == 1 ]]
grep -q 'ERROR 1062 ' "$work"/claim-error-*
read -r generation owner < <(query 'SELECT generation,owner_guid FROM legends_companion_binding')
next_owner=$((21-owner))
must_fail 1062 "INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES ($owner,21)"
must_fail 1451 'DELETE FROM characters WHERE guid=20'
record="INSERT INTO legends_companion_milestone(generation,memory_epoch,slot,kind,event_id,subject_id) VALUES"
query "$record ($generation,1,0,1,'level-10',10)"
must_fail 1062 "$record ($generation,1,1,1,'level-10',10)"
must_fail 3819 "$record ($generation,1,64,1,'level-11',11)"
must_fail 3819 "$record ($generation,1,1,4,'unsupported',0)"
role="INSERT INTO legends_companion_role(generation,role) VALUES"
query "$role ($generation,1)"
must_fail 1062 "$role ($generation,3)"
must_fail 3819 "$role ($((generation+1000)),0)"
must_fail 3819 "UPDATE legends_companion_role SET role=4 WHERE generation=$generation"
must_fail 1452 "$role ($((generation+1000)),2)"
query "INSERT INTO legends_companion_role(generation,role) VALUES ($generation,3) ON DUPLICATE KEY UPDATE role=3"
persona="INSERT INTO legends_companion_persona(bot_guid,card,seed) VALUES"
must_fail 1452 "$persona (22,'card','seed')"
query "$persona (20,'You are Twenty.','seed'); $persona (21,'You are Twentyone.','seed')"
must_fail 1062 "$persona (20,'again','seed')"
must_fail 3819 "INSERT INTO legends_companion_journal(generation,memory_epoch,kind,text) VALUES ($generation,1,0,'x')"
must_fail 3819 "INSERT INTO legends_companion_journal(generation,memory_epoch,kind,text) VALUES ($generation,1,12,'x')"
must_fail 1452 "INSERT INTO legends_companion_journal(generation,memory_epoch,kind,text) VALUES ($generation,2,1,'x')"
chat_rows "$generation" 1 100
[[ $(chat_count) == 6 ]]
must_fail 1062 "INSERT INTO legends_companion_chat(scene,seq,generation,memory_epoch,bot_guid,speaker_guid,speaker_name,owner_speaking,channel,private,text,context)
    VALUES (100,0,$generation,1,20,10,'Owner',1,'say',0,'again','{}')"
must_fail 3819 "UPDATE legends_companion_chat SET state=4"
must_fail 3819 "UPDATE legends_companion_lookup SET state=3"
must_fail 1452 "INSERT INTO legends_companion_lookup(chat_id,kind) VALUES (999999,'next')"
for _ in 1 2; do
    for migration in CompanionChat CompanionRole CompanionMemory Companion; do
        "${client[@]}" companion_fixture < "$sql/$migration/uninstall.sql"
    done
    install_schema
done
"${admin[@]}" shutdown
wait "$pid"
pid=''
start
[[ $(query 'SELECT COUNT(*) FROM legends_companion_milestone') == 1 ]]
[[ $(query 'SELECT generation FROM legends_companion_binding WHERE bot_guid=20') == "$generation" ]]
[[ $(query "SELECT role FROM legends_companion_role WHERE generation=$generation") == 3 ]]
[[ $(chat_count) == 6 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_persona') == 2 ]]
# Chat history holds the epoch in place: forget must delete it in the same transaction.
must_fail 1451 "START TRANSACTION; DELETE FROM legends_companion_milestone WHERE generation=$generation;
       UPDATE legends_companion_binding SET memory_epoch=memory_epoch+1 WHERE generation=$generation; COMMIT;"
[[ $(query 'SELECT COUNT(*) FROM legends_companion_milestone') == 1 ]]
# A future forget operation must serialize on the binding and bump the epoch in
# the same transaction as the delete. The old token must not admit late writes.
query "START TRANSACTION; SELECT generation FROM legends_companion_binding WHERE generation=$generation FOR UPDATE;
       DELETE FROM legends_companion_milestone WHERE generation=$generation;
       DELETE FROM legends_companion_chat WHERE generation=$generation AND memory_epoch=1;
       DELETE FROM legends_companion_journal WHERE generation=$generation AND memory_epoch=1;
       DELETE FROM legends_companion_seen WHERE generation=$generation AND memory_epoch=1;
       DELETE FROM legends_companion_chat_line WHERE generation=$generation AND memory_epoch=1;
       DELETE FROM legends_companion_chat_summary WHERE generation=$generation AND memory_epoch=1;
       UPDATE legends_companion_binding SET memory_epoch=memory_epoch+1 WHERE generation=$generation; COMMIT;" >/dev/null
[[ $(chat_count) == 0 ]]
# The bridge's guarded summary write admits nothing for a forgotten epoch.
query "INSERT INTO legends_companion_chat_summary (generation,memory_epoch,journey,personal) SELECT generation,memory_epoch,'j','p'
       FROM legends_companion_binding WHERE generation=$generation AND memory_epoch=1"
[[ $(chat_count) == 0 ]]
must_fail 1452 "INSERT INTO legends_companion_journal(generation,memory_epoch,kind,text) VALUES ($generation,1,2,'stale')"
chat_rows "$generation" 2 101
[[ $(chat_count) == 6 ]]
must_fail 1452 "$record ($generation,1,0,1,'stale-after-forget',10)"
query "$record ($generation,2,0,2,'boss-a',21)"
query "DELETE FROM legends_companion_binding WHERE owner_guid=$owner AND generation=$generation;
       INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES ($next_owner,20)"
[[ $(query 'SELECT COUNT(*) FROM legends_companion_milestone') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_role') == 0 ]]
[[ $(chat_count) == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_persona') == 2 ]]
new_generation=$(query 'SELECT generation FROM legends_companion_binding WHERE bot_guid=20')
[[ $new_generation -gt $generation ]]
must_fail 1452 "$record ($generation,2,0,2,'stale-after-release',21)"
chat_rows "$new_generation" 1 102
query "$record ($new_generation,1,0,3,'death-a',0); $role ($new_generation,2); DELETE FROM characters WHERE guid=$next_owner"
[[ $(chat_count) == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_binding') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_milestone') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_role') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_pool') == 2 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_persona') == 2 ]]
query "INSERT INTO legends_companion_binding(owner_guid,bot_guid) VALUES ($owner,20)"
soft_generation=$(query 'SELECT generation FROM legends_companion_binding WHERE bot_guid=20')
query "$record ($soft_generation,1,0,3,'death-b',0); $role ($soft_generation,1); UPDATE characters SET account=0,deleteDate=UNIX_TIMESTAMP() WHERE guid=$owner;
       UPDATE characters SET account=9,deleteDate=NULL WHERE guid=$owner"
[[ $(query 'SELECT COUNT(*) FROM legends_companion_binding') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_milestone') == 0 ]]
[[ $(query 'SELECT COUNT(*) FROM legends_companion_role') == 0 ]]
query 'DELETE FROM legends_companion_pool WHERE bot_guid=21'
[[ $(query 'SELECT COUNT(*) FROM legends_companion_persona') == 1 ]]
echo 'Companion storage: contention, caps, dedup, roles, chat history, personalities, reinstall, restart, forget, release/rebind, hard-delete and soft-delete/restore checks passed.'
