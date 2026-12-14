// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Makes the Ed25519 key pair that signs licence tokens.
//   node scripts/keygen.mjs [--force]
// The private key goes to signing-key.pkcs8.b64 (git ignores it); upload it as the
// LICENSE_SIGNING_KEY secret and keep a copy somewhere safe. The public key is printed: it goes into
// the app (NetloomLicensePublicKeys in project.yml). Keep old public keys in the app after a key
// change, so tokens signed with the old key stay valid until they expire.

import { createHash } from "node:crypto";
import { existsSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const out = fileURLToPath(new URL("../signing-key.pkcs8.b64", import.meta.url));

if (existsSync(out) && !process.argv.includes("--force")) {
    console.error(`${out} already exists; pass --force to replace it (tokens signed with it stop verifying).`);
    process.exit(1);
}

const pair = await crypto.subtle.generateKey({ name: "Ed25519" }, true, ["sign", "verify"]);
const pkcs8 = Buffer.from(await crypto.subtle.exportKey("pkcs8", pair.privateKey)).toString("base64");
const raw = Buffer.from(await crypto.subtle.exportKey("raw", pair.publicKey));
const kid = createHash("sha256").update(raw).digest("hex").slice(0, 16);

writeFileSync(out, pkcs8 + "\n", { mode: 0o600 });

console.log(`private key: ${out}`);
console.log(`public key (base64url, for NetloomLicensePublicKeys): ${raw.toString("base64url")}`);
console.log(`kid: ${kid}`);
console.log("upload (PowerShell): Get-Content signing-key.pkcs8.b64 | npx wrangler secret put LICENSE_SIGNING_KEY");
