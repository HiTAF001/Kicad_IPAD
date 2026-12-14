// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Turns a master-key hashes file into SQL for D1. The keys themselves never leave your machine and
// the hashes never enter git.
//   node scripts/seed-master-keys.mjs <hashes.json> [--bind label=email ...] [--out master-keys.seed.sql]
//   npx wrangler d1 execute netloom_license --remote --file master-keys.seed.sql
// The hashes file: { "keys": [ { "label": "friend-1", "sha256": "<64 hex digits>" }, ... ] }; other
// fields are ignored. Labels that are in D1 already are left alone. --bind links a key to an address
// (e.g. the App Review account). Git ignores *.seed.sql; delete the file once it has run.

import { readFileSync, writeFileSync } from "node:fs";
import { resolve } from "node:path";

const LABEL = /^[A-Za-z0-9][A-Za-z0-9._-]{0,39}$/;
const HASH = /^[0-9a-f]{64}$/;
const EMAIL = /^[^\s@<>()",;:\\[\]]{1,64}@([a-z0-9-]+\.)+[a-z0-9-]{2,63}$/;

function fail(message) {
    console.error(message);
    process.exit(1);
}

const args = process.argv.slice(2);
const binds = [];
let input = null;
let out = "master-keys.seed.sql";

for (let i = 0; i < args.length; i++) {
    const arg = args[i];

    if (arg === "--bind") {
        binds.push(args[++i] ?? "");
    } else if (arg === "--out") {
        out = args[++i] ?? fail("--out needs a file name");
    } else if (input === null && !arg.startsWith("--")) {
        input = arg;
    } else {
        fail(`unknown argument: ${arg}`);
    }
}

if (input === null) {
    fail("usage: node scripts/seed-master-keys.mjs <hashes.json> [--bind label=email ...] [--out file.seed.sql]");
}

if (!out.endsWith(".seed.sql")) {
    fail("--out must end in .seed.sql (git ignores those files)");
}

let data;

try {
    data = JSON.parse(readFileSync(input, "utf8"));
} catch (error) {
    fail(`cannot read ${input}: ${error.message}`);
}

const keys = Array.isArray(data?.keys) ? data.keys : fail("the hashes file has no \"keys\" list");
const labels = new Set();
const hashes = new Set();

for (const key of keys) {
    const label = typeof key?.label === "string" ? key.label : "";

    if (!LABEL.test(label)) {
        fail(`bad label: ${JSON.stringify(String(key?.label ?? "")).slice(0, 42)}`);
    }

    if (typeof key.sha256 !== "string" || !HASH.test(key.sha256)) {
        fail(`bad sha256 for ${label} (64 lower-case hex digits)`);
    }

    if (labels.has(label) || hashes.has(key.sha256)) {
        fail(`${label} is in the file twice`);
    }

    labels.add(label);
    hashes.add(key.sha256);
}

const bindings = binds.map((bind) => {
    const at = bind.indexOf("=");
    const label = at > 0 ? bind.slice(0, at) : bind;
    const email = at > 0 ? bind.slice(at + 1).trim().toLowerCase() : "";

    if (!labels.has(label)) {
        fail(`--bind ${label}: no such label in the hashes file`);
    }

    if (!EMAIL.test(email) || email.includes("..") || email.length > 254) {
        fail(`--bind ${label}: not an email address`);
    }

    return { label, email };
});

const now = Math.floor(Date.now() / 1000);
const quote = (text) => `'${text.replace(/'/g, "''")}'`;
const lines = ["-- Netloom master keys, made by scripts/seed-master-keys.mjs. Do not commit; delete after use."];

for (const key of keys) {
    lines.push(`INSERT INTO master_keys (label, key_hash, created_at) VALUES (${quote(key.label)}, ${quote(key.sha256)}, `
               + `${now}) ON CONFLICT DO NOTHING;`);
}

for (const { label, email } of bindings) {
    lines.push(`UPDATE master_keys SET bound_email = ${quote(email)}, bound_at = ${now} `
               + `WHERE label = ${quote(label)} AND revoked_at IS NULL;`);
}

const path = resolve(out);
writeFileSync(path, lines.join("\n") + "\n", { mode: 0o600 });
console.log(`${keys.length} keys and ${bindings.length} bindings written to ${path}`);
