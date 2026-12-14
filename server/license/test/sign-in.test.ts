// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Master keys, sign-in with Google, GitHub and Apple, and sending mail over SMTP. The providers are
// played by a fake fetch that signs ID tokens with a test RSA key; SMTP talks to a scripted server.

import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { describe, test } from "node:test";
import { fileURLToPath } from "node:url";
import { STATE_TTL, TICKET_TTL, cleanup } from "../src/app.ts";
import { base64Decode, base64UrlEncode, openText, randomBytes, sha256Base64Url, sha256Hex,
         verifyToken } from "../src/crypto.ts";
import type { Fetch } from "../src/jwt.ts";
import { clearJwksCache } from "../src/jwt.ts";
import { mailerFromEnv } from "../src/mail.ts";
import { hashMasterKey, normalizeMasterKey } from "../src/master.ts";
import { encodeHeader, sendSmtp } from "../src/smtp.ts";
import type { SocketFactory } from "../src/smtp.ts";
import type { Env } from "../src/types.ts";
import { SqliteD1 } from "./d1-sqlite.ts";
import { ADMIN, PEPPER, PUBLIC_KEY, setup } from "./harness.ts";
import type { Setup } from "./harness.ts";

const encoder = new TextEncoder();
const decoder = new TextDecoder();

// MARK: - Fake providers

const rsa = await crypto.subtle.generateKey({ name: "RSASSA-PKCS1-v1_5", modulusLength: 2048,
                                              publicExponent: new Uint8Array([1, 0, 1]), hash: "SHA-256" },
                                            true, ["sign", "verify"]) as CryptoKeyPair;
const other = await crypto.subtle.generateKey({ name: "RSASSA-PKCS1-v1_5", modulusLength: 2048,
                                                publicExponent: new Uint8Array([1, 0, 1]), hash: "SHA-256" },
                                              true, ["sign", "verify"]) as CryptoKeyPair;
const rsaJwk = await crypto.subtle.exportKey("jwk", rsa.publicKey) as JsonWebKey;
const ec = await crypto.subtle.generateKey({ name: "ECDSA", namedCurve: "P-256" }, true,
                                           ["sign", "verify"]) as CryptoKeyPair;
const APPLE_P8 = "-----BEGIN PRIVATE KEY-----\n"
    + Buffer.from(await crypto.subtle.exportKey("pkcs8", ec.privateKey)).toString("base64").replace(/.{64}/g, "$&\n")
    + "\n-----END PRIVATE KEY-----\n";

const GOOGLE_ID = "netloom-test.apps.googleusercontent.com";
const GITHUB_ID = "Iv1.netloomtest";
const APPLE_ID = "io.github.hitaf001.netloom";
const TEAM = "TEAM123456";
const KEY_ID = "KEY1234567";

const PROVIDERS: Partial<Env> = {
    GOOGLE_CLIENT_ID: GOOGLE_ID, GOOGLE_CLIENT_SECRET: "google-secret",
    GITHUB_CLIENT_ID: GITHUB_ID, GITHUB_CLIENT_SECRET: "github-secret",
    APPLE_CLIENT_ID: APPLE_ID, APPLE_TEAM_ID: TEAM, APPLE_KEY_ID: KEY_ID, APPLE_PRIVATE_KEY: APPLE_P8,
};

const json64 = (value: unknown) => base64UrlEncode(encoder.encode(JSON.stringify(value)));

async function signJwt(claims: Record<string, unknown>, key = rsa.privateKey, kid = "k1"): Promise<string> {
    const input = `${json64({ alg: "RS256", kid, typ: "JWT" })}.${json64(claims)}`;
    const signature = await crypto.subtle.sign({ name: "RSASSA-PKCS1-v1_5" }, key, encoder.encode(input));
    return `${input}.${base64UrlEncode(signature)}`;
}

/** Apple's client secret, as the server made it: ES256 by our Sign in with Apple key. */
async function appleSecretOk(secret: string | null, now: number): Promise<boolean> {
    const parts = (secret ?? "").split(".");

    if (parts.length !== 3) {
        return false;
    }

    const ok = await crypto.subtle.verify({ name: "ECDSA", hash: "SHA-256" }, ec.publicKey,
                                          base64Decode(parts[2]) as BufferSource, encoder.encode(`${parts[0]}.${parts[1]}`));
    const header = JSON.parse(decoder.decode(base64Decode(parts[0])));
    const claims = JSON.parse(decoder.decode(base64Decode(parts[1])));

    return ok && header.alg === "ES256" && header.kid === KEY_ID && claims.iss === TEAM && claims.sub === APPLE_ID
        && claims.aud === "https://appleid.apple.com" && claims.iat === now && claims.exp > now;
}

function providers(clock: { t: number }) {
    const world = {
        google: { sub: "g-1", email: "ada@example.com", email_verified: true as boolean | string },
        github: { id: 42, emails: [{ email: "ada@example.com", primary: true, verified: true }] },
        apple: { refresh: "apple-refresh-1", tokenFails: false },
        revoked: [] as string[],
        down: false,
    };

    const fetch: Fetch = async (input, init) => {
        const url = String(input);
        const form = new URLSearchParams(typeof init?.body === "string" ? init.body : "");
        const auth = new Headers(init?.headers).get("authorization");
        const reply = (body: unknown, status = 200) => new Response(JSON.stringify(body), {
            status, headers: { "content-type": "application/json" } });

        if (world.down) {
            return reply({ error: "temporarily_unavailable" }, 503);
        }

        switch (url) {
        case "https://www.googleapis.com/oauth2/v3/certs":
        case "https://appleid.apple.com/auth/keys":
            return reply({ keys: [{ kty: "RSA", kid: "k1", alg: "RS256", use: "sig", n: rsaJwk.n, e: rsaJwk.e }] });
        case "https://oauth2.googleapis.com/token":
            if (form.get("code") !== "good-code" || form.get("client_secret") !== "google-secret"
                || form.get("redirect_uri") === null) {
                return reply({ error: "invalid_grant" }, 400);
            }

            return reply({ id_token: await signJwt({ iss: "https://accounts.google.com", aud: GOOGLE_ID,
                                                     sub: world.google.sub, email: world.google.email,
                                                     email_verified: world.google.email_verified,
                                                     iat: clock.t, exp: clock.t + 3600 }) });
        case "https://github.com/login/oauth/access_token":
            // GitHub answers 200 with an error field
            return form.get("code") === "good-code" && form.get("client_secret") === "github-secret"
                ? reply({ access_token: "gho_test", token_type: "bearer" }) : reply({ error: "bad_verification_code" });
        case "https://api.github.com/user":
            return auth === "Bearer gho_test" ? reply({ id: world.github.id, login: "ada" }) : reply({}, 401);
        case "https://api.github.com/user/emails":
            return auth === "Bearer gho_test" ? reply(world.github.emails) : reply({}, 401);
        case "https://appleid.apple.com/auth/token":
            if (world.apple.tokenFails || !await appleSecretOk(form.get("client_secret"), clock.t)
                || form.get("code") !== "apple-code") {
                return reply({ error: "invalid_grant" }, 400);
            }

            return reply({ access_token: "a", refresh_token: world.apple.refresh, id_token: "x" });
        case "https://appleid.apple.com/auth/revoke":
            if (!await appleSecretOk(form.get("client_secret"), clock.t)) {
                return reply({ error: "invalid_client" }, 400);
            }

            world.revoked.push(form.get("token") ?? "");
            return new Response(null, { status: 200 });
        }

        return reply({ error: "unknown" }, 404);
    };

    return { world, fetch };
}

function social(vars: Partial<Env> = {}) {
    clearJwksCache();
    // the fake providers read the same clock as the server
    const shared = { get t() { return s.clock.t; } };
    const p = providers(shared);
    const s: Setup = setup({ ...PROVIDERS, ADMIN_TOKEN: ADMIN, ...vars }, { fetch: p.fetch });
    return { s, world: p.world };
}

interface WebResult {
    verifier: string;
    authorize: URL;
    location: string;
    ticket: string | null;
    error: string | null;
}

/** start -> provider -> callback; returns where the server sent the browser and the ticket in it. */
async function webSignIn(s: Setup, provider: "google" | "github", returnTo: string,
                         options: { code?: string | null; verifier?: string } = {}): Promise<WebResult> {
    const verifier = options.verifier ?? base64UrlEncode(randomBytes(32));
    const challenge = await sha256Base64Url(verifier);
    const start = await s.call("GET", `/v1/oauth/${provider}/start?challenge=${challenge}&return=${returnTo}`);
    assert.equal(start.status, 302, JSON.stringify(start.body));
    const authorize = new URL(start.headers.get("location")!);
    const state = authorize.searchParams.get("state");
    assert.ok(state, `no state in ${authorize}`);

    const code = options.code === undefined ? "good-code" : options.code;
    const query = new URLSearchParams({ state });

    if (code !== null) {
        query.set("code", code);
    } else {
        query.set("error", "access_denied");
    }

    const back = await s.call("GET", `/v1/oauth/${provider}/callback?${query}`);
    assert.equal(back.status, 302, String(back.body).slice(0, 200));
    const location = back.headers.get("location")!;
    const url = new URL(location);
    const params = url.protocol === "netloom:" ? url.searchParams : new URLSearchParams(url.hash.slice(1));

    return { verifier, authorize, location, ticket: params.get("ticket"), error: params.get("error") };
}

// MARK: - Master keys

const CROCKFORD = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

function newKey(): string {
    const body = Array.from(randomBytes(25), (b) => CROCKFORD[b % 32]).join("");
    return `NLM-${body.match(/.{5}/g)!.join("-")}`;
}

async function keyHash(key: string): Promise<string> {
    return hashMasterKey(normalizeMasterKey(key)!);
}

/** Adds keys with these labels through the admin endpoint; returns the keys. */
async function seed(s: Setup, labels: string[]): Promise<string[]> {
    const keys = labels.map(() => newKey());
    const body = { keys: await Promise.all(keys.map(async (k, i) => ({ label: labels[i], sha256: await keyHash(k) }))) };
    const r = await s.call("POST", "/v1/admin/master-keys", body, s.admin);
    assert.equal(r.status, 200, JSON.stringify(r.body));
    assert.equal(r.body.added, labels.length);
    return keys;
}

async function redeem(s: Setup, key: string, email: string) {
    const start = await s.call("POST", "/v1/master/start", { key, email });
    assert.equal(start.status, 200, JSON.stringify(start.body));
    return s.call("POST", "/v1/master/verify", { key, email, code: s.lastCode() });
}

describe("master keys", () => {
    test("normalising", () => {
        const body = "ABCDEFGHJKMNPQRSTVWXYZ012";
        assert.equal(normalizeMasterKey(`NLM-${body.match(/.{5}/g)!.join("-")}`), "NLM" + body);
        assert.equal(normalizeMasterKey(` nlm ${body.toLowerCase()} `), "NLM" + body);
        assert.equal(normalizeMasterKey(body), "NLM" + body);
        // Crockford readings: O is 0, I and L are 1
        assert.equal(normalizeMasterKey("NLM-OILAB-CDEFG-HJKMN-PQRST-VWXYZ"), "NLM011ABCDEFGHJKMNPQRSTVWXYZ");

        for (const bad of ["", "NLM", "NLM-ABCDE", body.slice(1), body + "0", "NLM-" + body.slice(0, 24) + "U", 42, null,
                           "x".repeat(81)]) {
            assert.equal(normalizeMasterKey(bad), null, String(bad));
        }
    });

    test("admin: add, list, link and revoke", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN });
        const [k1] = await seed(s, ["friend-1", "friend-2"]);

        assert.equal((await s.call("GET", "/v1/admin/master-keys")).status, 401);
        const list = await s.call("GET", "/v1/admin/master-keys", undefined, s.admin);
        assert.deepEqual(list.body.keys.map((k: any) => k.label), ["friend-1", "friend-2"]);
        assert.ok(!("key_hash" in list.body.keys[0]), "hashes stay on the server");

        // same label or same hash again: left alone
        const again = await s.call("POST", "/v1/admin/master-keys",
                                   { keys: [{ label: "friend-1", sha256: "0".repeat(64) },
                                            { label: "friend-9", sha256: await keyHash(k1) }] }, s.admin);
        assert.deepEqual(again.body, { added: 0, skipped: 2 });

        for (const bad of [{ keys: [] }, { keys: [{ label: "-x", sha256: "0".repeat(64) }] },
                           { keys: [{ label: "ok", sha256: "ABC" }] }, { keys: "x" },
                           { keys: Array.from({ length: 31 }, (_, i) => ({ label: `k${i}`, sha256: "0".repeat(64) })) }]) {
            assert.equal((await s.call("POST", "/v1/admin/master-keys", bad, s.admin)).status, 400, JSON.stringify(bad));
        }

        const bind = await s.call("POST", "/v1/admin/master-keys/bind", { label: "friend-2", email: "Bob@Example.com" },
                                  s.admin);
        assert.equal(bind.body.key.bound_email, "bob@example.com");
        assert.equal(bind.body.key.bound_at, s.clock.t);
        assert.equal((await s.signIn("bob@example.com")).body.account.plan, "master");

        const free = await s.call("POST", "/v1/admin/master-keys/bind", { label: "friend-2", email: null }, s.admin);
        assert.equal(free.body.key.bound_email, null);
        assert.equal((await s.call("POST", "/v1/admin/master-keys/bind", { label: "friend-2", email: "nope" }, s.admin))
                     .status, 400);
        assert.equal((await s.call("POST", "/v1/admin/master-keys/bind", { label: "nobody", email: null }, s.admin))
                     .status, 404);

        const revoked = await s.call("POST", "/v1/admin/master-keys/revoke", { label: "friend-1" }, s.admin);
        assert.equal(revoked.body.key.revoked_at, s.clock.t);
        const back = await s.call("POST", "/v1/admin/master-keys/revoke", { label: "friend-1", revoked: false }, s.admin);
        assert.equal(back.body.key.revoked_at, null);
        assert.equal((await s.call("POST", "/v1/admin/master-keys/revoke", { label: "nobody" }, s.admin)).status, 404);

        const off = setup();
        assert.equal((await off.call("GET", "/v1/admin/master-keys", undefined, off.admin)).status, 404);
    });

    test("redeemed on the web page, then the app signs in", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN });
        const [key] = await seed(s, ["friend-1"]);

        const start = await s.call("POST", "/v1/master/start", { key: key.toLowerCase(), email: "Ada@Example.com",
                                                                 lang: "tr" });
        assert.equal(start.status, 200, JSON.stringify(start.body));
        assert.match(s.mail.at(-1)!.subject, /anahtar doğrulama kodun/);

        const verify = await s.call("POST", "/v1/master/verify", { key: key.replace(/-/g, " "), email: "ada@example.com",
                                                                   code: s.lastCode() });
        assert.deepEqual(verify.body, { status: "bound", email: "ada@example.com", plan: "master" });
        assert.equal(s.db.dump("accounts").length, 0, "the key page makes no account");

        const app = await s.signIn("ada@example.com");
        assert.equal(app.body.account.plan, "master");
        assert.equal(app.body.account.until, null);
        const claims = (await verifyToken(app.body.license, PUBLIC_KEY))!;
        assert.equal(claims.plan, "master");
        assert.equal(claims.until, null);

        // master beats a Pro grant; revoking falls back to it
        await s.call("POST", "/v1/admin/grant", { email: "ada@example.com", plan: "pro" }, s.admin);
        const refresh = () => s.call("POST", "/v1/license/refresh", {}, s.bearer(app.body.session));
        assert.equal((await refresh()).body.account.plan, "master");
        await s.call("POST", "/v1/admin/master-keys/revoke", { label: "friend-1" }, s.admin);
        assert.equal((await refresh()).body.account.plan, "pro");

        const info = await s.call("GET", "/v1/admin/account?email=ada@example.com", undefined, s.admin);
        assert.deepEqual(info.body.master_keys, ["friend-1"]);
    });

    test("a key belongs to its first address", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN });
        const [key, spare] = await seed(s, ["friend-1", "friend-2"]);

        // both ask for a code before either links it; the first to verify wins
        await s.call("POST", "/v1/master/start", { key, email: "ada@example.com" });
        const adaCode = s.lastCode();
        await s.call("POST", "/v1/master/start", { key, email: "bob@example.com" });
        const bobCode = s.lastCode();
        assert.equal((await s.call("POST", "/v1/master/verify", { key, email: "ada@example.com", code: adaCode }))
                     .body.status, "bound");
        const late = await s.call("POST", "/v1/master/verify", { key, email: "bob@example.com", code: bobCode });
        assert.equal(late.status, 409);
        assert.equal(late.body.error, "key_used");

        const sent = s.mail.length;
        const taken = await s.call("POST", "/v1/master/start", { key, email: "bob@example.com" });
        assert.equal(taken.body.error, "key_used");
        assert.equal(s.mail.length, sent, "no mail for a key that is taken");

        s.clock.t += 61;
        assert.equal((await redeem(s, key, "ada@example.com")).body.status, "already");

        for (const bad of ["NLM-12345", newKey(), 7]) {
            const r = await s.call("POST", "/v1/master/start", { key: bad, email: "bob@example.com" });
            assert.equal(r.body.error, "invalid_key", String(bad));
        }

        assert.equal(s.mail.length, sent + 1);

        await s.call("POST", "/v1/admin/master-keys/revoke", { label: "friend-2" }, s.admin);
        const revoked = await s.call("POST", "/v1/master/start", { key: spare, email: "bob@example.com" });
        assert.equal(revoked.status, 403);
        assert.equal(revoked.body.error, "key_revoked");
    });

    test("a code is for the key it was asked for", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN });
        const [k1, k2] = await seed(s, ["friend-1", "friend-2"]);

        await s.call("POST", "/v1/master/start", { key: k1, email: "ada@example.com" });
        const code = s.lastCode();
        assert.equal((await s.call("POST", "/v1/master/verify", { key: k2, email: "ada@example.com", code }))
                     .body.error, "invalid_code");
        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code })).body.error,
                     "invalid_code");
        assert.equal((await s.call("POST", "/v1/master/verify", { key: k1, email: "ada@example.com", code }))
                     .body.status, "bound");
        assert.equal((await s.call("POST", "/v1/master/verify", { key: "bad", email: "ada@example.com", code }))
                     .body.error, "invalid_key");
    });

    test("deleting the account frees the key, except the App Review account's", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN, REVIEW_EMAIL: "review@example.com", REVIEW_CODE: "246810" });
        const [friend] = await seed(s, ["friend-1", "review"]);
        await s.call("POST", "/v1/admin/master-keys/bind", { label: "review", email: "review@example.com" }, s.admin);

        // App Review signs in with the fixed code, never sees a key
        await s.call("POST", "/v1/auth/start", { email: "review@example.com" });
        const review = await s.call("POST", "/v1/auth/verify", { email: "review@example.com", code: "246810" });
        assert.equal(review.body.account.plan, "master");
        assert.equal((await s.call("POST", "/v1/account/delete", {}, s.bearer(review.body.session))).status, 200);

        await redeem(s, friend, "ada@example.com");
        const ada = await s.signIn("ada@example.com");
        assert.equal((await s.call("POST", "/v1/account/delete", {}, s.bearer(ada.body.session))).status, 200);

        const keys = Object.fromEntries(s.db.dump("master_keys").map((k) => [k.label, k.bound_email]));
        assert.deepEqual(keys, { "friend-1": null, review: "review@example.com" });

        // the friend's key can be linked again
        s.clock.t += 61;
        assert.equal((await redeem(s, friend, "ada@new.example")).body.status, "bound");
    });

    test("the key pages", async () => {
        const s = setup();
        const tr = await s.call("GET", "/anahtar");
        assert.equal(tr.status, 200);
        assert.match(tr.headers.get("content-type")!, /text\/html/);
        assert.match(tr.body, /<html lang="tr">/);
        assert.match(tr.body, /Netloom master anahtarı/);
        assert.match(tr.body, /id="key"/);
        assert.doesNotMatch(tr.body, /data-provider="/, "no Google or GitHub buttons when they are off");
        const nonce = /'nonce-([^']+)'/.exec(tr.headers.get("content-security-policy")!)![1];
        assert.match(tr.body, new RegExp(`<script nonce="${nonce}">`));
        assert.equal(tr.headers.get("x-frame-options"), "DENY");

        const en = await s.call("GET", "/key");
        assert.match(en.body, /Netloom master key/);
        assert.match(en.body, /\/v1\/master\/ticket/);

        const withProviders = setup(PROVIDERS);
        const page = (await withProviders.call("GET", "/ogrenci")).body;
        assert.match(page, /data-provider="google"/);
        assert.match(page, /data-provider="github"/);
        assert.doesNotMatch(page, /id="key"/);

        assert.equal((await s.call("GET", "/toString")).status, 404);
        assert.equal((await s.call("GET", "/hasOwnProperty")).status, 404);
    });

    test("seed script", async () => {
        const dir = mkdtempSync(join(tmpdir(), "netloom-seed-"));
        const script = fileURLToPath(new URL("../scripts/seed-master-keys.mjs", import.meta.url));
        const run = (...args: string[]) => spawnSync(process.execPath, [script, ...args], { encoding: "utf8" });

        try {
            const keys = [newKey(), newKey()];
            const file = join(dir, "hashes.json");
            const out = join(dir, "master-keys.seed.sql");
            writeFileSync(file, JSON.stringify({ format: "test", keys: [
                { label: "friend-1", sha256: await keyHash(keys[0]) },
                { label: "review", sha256: await keyHash(keys[1]) }] }));

            const ok = run(file, "--bind", "review=Review@Example.com", "--out", out);
            assert.equal(ok.status, 0, ok.stderr);
            assert.doesNotMatch(ok.stdout + ok.stderr, /[0-9a-f]{64}/, "hashes are not printed");

            const db = new SqliteD1();
            const sql = readFileSync(out, "utf8");
            db.db.exec(sql);
            db.db.exec(sql);   // running it twice changes nothing
            const rows = db.dump("master_keys");
            assert.equal(rows.length, 2);
            assert.equal(rows.find((r) => r.label === "review")!.bound_email, "review@example.com");
            assert.equal(rows.find((r) => r.label === "friend-1")!.key_hash, await keyHash(keys[0]));

            assert.notEqual(run(file, "--out", join(dir, "keys.sql")).status, 0, "only *.seed.sql");
            assert.notEqual(run(file, "--bind", "nobody=a@b.com", "--out", out).status, 0);
            assert.notEqual(run(file, "--bind", "review=not-an-address", "--out", out).status, 0);
            writeFileSync(file, JSON.stringify({ keys: [{ label: "x", sha256: "short" }] }));
            assert.notEqual(run(file, "--out", out).status, 0);
            assert.notEqual(run().status, 0);
        } finally {
            rmSync(dir, { recursive: true, force: true });
        }
    });
});

// MARK: - SMTP

function smtpServer(replies: { greeting?: string; auth?: string; rcpt?: string } = {}) {
    const commands: string[] = [];
    let data = "";
    let push!: (text: string) => void;
    let opened: { host: string; port: number } | null = null;
    let closed = false;
    let inData = false;
    let pending = "";

    const readable = new ReadableStream<Uint8Array>({
        start(controller) {
            push = (text) => controller.enqueue(encoder.encode(text));
        },
    });
    const writable = new WritableStream<Uint8Array>({
        write(chunk) {
            pending += decoder.decode(chunk);

            for (let end = pending.indexOf("\r\n"); end >= 0; end = pending.indexOf("\r\n")) {
                const line = pending.slice(0, end);
                pending = pending.slice(end + 2);

                if (inData) {
                    if (line === ".") {
                        inData = false;
                        push("250 2.0.0 OK queued\r\n");
                    } else {
                        data += line + "\r\n";
                    }

                    continue;
                }

                commands.push(line);
                const verb = line.split(/[ :]/)[0].toUpperCase();
                const answer: Record<string, string> = {
                    EHLO: "250-smtp.test at your service\r\n250-AUTH LOGIN PLAIN\r\n250 SMTPUTF8\r\n",
                    AUTH: replies.auth ?? "235 2.7.0 Accepted\r\n",
                    MAIL: "250 2.1.0 OK\r\n",
                    RCPT: replies.rcpt ?? "250 2.1.5 OK\r\n",
                    DATA: "354 Go ahead\r\n",
                    QUIT: "221 2.0.0 closing connection\r\n",
                };
                inData = verb === "DATA";
                push(answer[verb] ?? "502 5.5.1 Unrecognized command\r\n");
            }
        },
    });

    const factory: SocketFactory = async (host, port) => {
        opened = { host, port };
        push(replies.greeting ?? "220 smtp.test ESMTP ready\r\n");
        return { readable, writable, close: async () => { closed = true; } };
    };

    return { factory, commands, get data() { return data; }, get opened() { return opened; },
             get closed() { return closed; } };
}

/** The decoded text of one MIME part of the message the server received. */
function mimePart(data: string, type: string): string {
    const part = data.split(/\r\n--netloom_[0-9a-f]+/).find((p) => p.includes(`Content-Type: ${type}`))!;
    return decoder.decode(base64Decode(part.split("\r\n\r\n")[1].replace(/\s+/g, "")));
}

function decodeWords(header: string): string {
    return header.replace(/\r\n /g, "").replace(/=\?UTF-8\?B\?([^?]+)\?=/g,
                                                (_, b64) => decoder.decode(base64Decode(b64)));
}

describe("SMTP", () => {
    const cfg = { host: "smtp.test", port: 465, user: "codes@example.com", password: "app-password-123",
                  fromName: "Netloom", fromAddress: "codes@example.com" };
    const message = { to: "ada@example.com", subject: "Netloom giriş kodun: 012345",
                      text: "Netloom'a giriş kodun:\n\n012345", html: "<p>012345</p>" };

    test("a whole conversation", async () => {
        const server = smtpServer();
        await sendSmtp(server.factory, cfg, message, new Date(Date.UTC(2026, 10, 28, 12)));

        const nul = String.fromCharCode(0);
        assert.deepEqual(server.commands, [
            "EHLO netloom-license",
            "AUTH PLAIN " + Buffer.from(`${nul}codes@example.com${nul}app-password-123`).toString("base64"),
            "MAIL FROM:<codes@example.com>",
            "RCPT TO:<ada@example.com>",
            "DATA",
            "QUIT",
        ]);
        assert.ok(server.closed);

        const subject = /^Subject: (.*(?:\r\n .*)*)/m.exec(server.data)![1];
        assert.match(subject, /^=\?UTF-8\?B\?/, "non-ASCII subjects are encoded");
        assert.equal(decodeWords(subject), message.subject);
        assert.match(server.data, /^From: Netloom <codes@example\.com>\r$/m);
        assert.match(server.data, /^To: <ada@example\.com>\r$/m);
        assert.match(server.data, /^Date: Sat, 28 Nov 2026 12:00:00 GMT\r$/m);
        assert.equal(mimePart(server.data, "text/plain"), message.text);
        assert.equal(mimePart(server.data, "text/html"), message.html);
        assert.ok(server.data.split("\r\n").every((l) => l.length <= 998), "line length limit");

        assert.equal(encodeHeader("plain ASCII"), "plain ASCII");
        const long = "ğüşiöç".repeat(20);
        assert.equal(decodeWords(encodeHeader(long)), long);
        assert.ok(encodeHeader(long).split("\r\n ").every((w) => w.length <= 75));
    });

    test("refusals, time-outs and bad addresses", async () => {
        const auth = smtpServer({ auth: "535 5.7.8 Username and Password not accepted\r\n" });
        await assert.rejects(sendSmtp(auth.factory, cfg, message), (error: Error) => {
            assert.match(error.message, /AUTH answered 535/);
            assert.doesNotMatch(error.message, /app-password/);
            return true;
        });
        assert.ok(auth.closed);

        const rcpt = smtpServer({ rcpt: "550 5.1.1 No such user\r\n" });
        await assert.rejects(sendSmtp(rcpt.factory, cfg, message), /RCPT TO answered 550/);

        const silent = smtpServer({ greeting: "" });
        await assert.rejects(sendSmtp(silent.factory, cfg, message, new Date(), 50), /timed out/);

        await assert.rejects(sendSmtp(smtpServer().factory, cfg, { ...message, to: "a@b.com>\r\nRCPT TO:<x@y.com" }),
                             /bad address/);
    });

    test("the smtp mailer", async () => {
        const db = new SqliteD1();
        const base = { DB: db, EMAIL_PROVIDER: "smtp" };
        assert.equal(mailerFromEnv({ ...base, SMTP_USER: "codes@example.com" }), null, "no password");
        assert.equal(mailerFromEnv({ ...base, SMTP_PASSWORD: "x" }), null, "no user");

        const server = smtpServer();
        const mailer = mailerFromEnv({ ...base, SMTP_USER: "codes@example.com", SMTP_PASSWORD: "app-password-123" },
                                     server.factory)!;
        await mailer.send(message);
        assert.deepEqual(server.opened, { host: "smtp.gmail.com", port: 465 });
        assert.match(server.data, /^From: Netloom <codes@example\.com>\r$/m);

        const custom = smtpServer();
        await mailerFromEnv({ ...base, SMTP_USER: "codes@example.com", SMTP_PASSWORD: "p", SMTP_HOST: "mail.example.com",
                              SMTP_PORT: "2465", MAIL_FROM: "Netloom Kod <codes@example.com>" }, custom.factory)!
            .send(message);
        assert.deepEqual(custom.opened, { host: "mail.example.com", port: 2465 });
        assert.match(custom.data, /^From: Netloom Kod <codes@example\.com>\r$/m);
    });
});

// MARK: - Google and GitHub

describe("sign-in with Google and GitHub", () => {
    test("the app signs in with Google; accounts are linked by address", async () => {
        const { s, world } = social();
        await s.signIn("ada@example.com");

        const r = await webSignIn(s, "google", "app");
        assert.equal(`${r.authorize.origin}${r.authorize.pathname}`, "https://accounts.google.com/o/oauth2/v2/auth");
        assert.equal(r.authorize.searchParams.get("client_id"), GOOGLE_ID);
        assert.equal(r.authorize.searchParams.get("redirect_uri"), "https://license.test/v1/oauth/google/callback");
        assert.equal(r.authorize.searchParams.get("scope"), "openid email");
        assert.match(r.location, /^netloom:\/\/auth\?ticket=nlt_/);

        const done = await s.call("POST", "/v1/auth/ticket", { ticket: r.ticket, verifier: r.verifier, device: "iPad" });
        assert.equal(done.status, 200, JSON.stringify(done.body));
        assert.match(done.body.session, /^nls_/);
        assert.equal(done.body.account.email, "ada@example.com");
        assert.equal((await verifyToken(done.body.license, PUBLIC_KEY))!.email, "ada@example.com");
        assert.equal(s.db.dump("accounts").length, 1, "linked to the account made with a code");
        assert.deepEqual(s.db.dump("identities").map((i) => [i.provider, i.subject, i.email]),
                         [["google", "g-1", "ada@example.com"]]);
        assert.equal(s.db.dump("oauth_states").length, 0);
        assert.equal(s.db.dump("login_tickets").length, 0);

        // the address changes at Google: the identity still finds the account
        world.google.email = "ada@new.example";
        const again = await webSignIn(s, "google", "app");
        const second = await s.call("POST", "/v1/auth/ticket", { ticket: again.ticket, verifier: again.verifier });
        assert.equal(second.body.account.email, "ada@example.com");
        assert.equal(s.db.dump("accounts").length, 1);
    });

    test("GitHub: the primary verified address", async () => {
        const { s, world } = social();
        world.github.emails = [{ email: "old@example.com", primary: false, verified: true },
                               { email: "Ada@Example.com", primary: true, verified: true }];

        const r = await webSignIn(s, "github", "app");
        assert.equal(`${r.authorize.origin}${r.authorize.pathname}`, "https://github.com/login/oauth/authorize");
        assert.equal(r.authorize.searchParams.get("scope"), "user:email");
        assert.equal(r.authorize.searchParams.get("redirect_uri"), "https://license.test/v1/oauth/github/callback");
        const done = await s.call("POST", "/v1/auth/ticket", { ticket: r.ticket, verifier: r.verifier });
        assert.equal(done.body.account.email, "ada@example.com");

        // Google with the same address joins the same account
        const google = await webSignIn(s, "google", "app");
        await s.call("POST", "/v1/auth/ticket", { ticket: google.ticket, verifier: google.verifier });
        assert.equal(s.db.dump("accounts").length, 1);
        assert.deepEqual(s.db.dump("identities").map((i) => i.provider).sort(), ["github", "google"]);

        const info = await s.call("GET", "/v1/admin/account?email=ada@example.com", undefined, s.admin);
        assert.deepEqual(info.body.providers, ["github", "google"]);

        world.github.emails = [{ email: "ada@example.com", primary: true, verified: false }];
        world.github.id = 43;
        assert.equal((await webSignIn(s, "github", "app")).error, "email_unverified");
        assert.equal((await webSignIn(s, "github", "app", { code: "stale" })).error, "provider_failed");
    });

    test("a ticket works once, with its verifier, in its place", async () => {
        const { s } = social();
        const r = await webSignIn(s, "google", "app");
        const stored = s.db.dump("login_tickets");
        assert.equal(stored.length, 1);
        assert.notEqual(stored[0].ticket_hash, r.ticket, "only a keyed hash is stored");

        const wrongVerifier = base64UrlEncode(randomBytes(32));
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: r.ticket, verifier: wrongVerifier }))
                     .body.error, "invalid_ticket");
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: r.ticket, verifier: r.verifier }))
                     .body.error, "invalid_ticket", "a wrong verifier used the ticket up");

        const once = await webSignIn(s, "google", "app");
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: once.ticket, verifier: once.verifier }))
                     .status, 200);
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: once.ticket, verifier: once.verifier }))
                     .body.error, "invalid_ticket");

        const late = await webSignIn(s, "google", "app");
        s.clock.t += TICKET_TTL + 1;
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: late.ticket, verifier: late.verifier }))
                     .body.error, "invalid_ticket");

        const app = await webSignIn(s, "google", "app");
        assert.equal((await s.call("POST", "/v1/student/ticket", { ticket: app.ticket, verifier: app.verifier }))
                     .body.error, "invalid_ticket", "an app ticket is not for the student page");
        const page = await webSignIn(s, "google", "ogrenci");
        assert.equal((await s.call("POST", "/v1/auth/ticket", { ticket: page.ticket, verifier: page.verifier }))
                     .body.error, "invalid_ticket", "a page ticket is not for the app");

        for (const body of [{}, { ticket: "nlt_short", verifier: r.verifier }, { ticket: r.ticket, verifier: "short" }]) {
            assert.equal((await s.call("POST", "/v1/auth/ticket", body)).body.error, "invalid_ticket");
        }
    });

    test("the account page signs in with GitHub", async () => {
        const { s } = social();
        const r = await webSignIn(s, "github", "hesap");
        assert.match(r.location, /^https:\/\/license\.test\/hesap#ticket=nlt_/);

        const done = await s.call("POST", "/v1/auth/ticket", { ticket: r.ticket, verifier: r.verifier,
                                                              device: "Web · Safari, macOS" });
        assert.equal(done.status, 200, JSON.stringify(done.body));
        const info = await s.call("GET", "/v1/account", undefined, s.bearer(done.body.session));
        assert.equal(info.body.account.email, "ada@example.com");
        assert.deepEqual(info.body.providers, ["github"]);
        assert.equal(info.body.sessions[0].device, "Web · Safari, macOS");

        const en = await webSignIn(s, "google", "account");
        assert.match(en.location, /^https:\/\/license\.test\/account#ticket=nlt_/);
        assert.equal((await s.call("POST", "/v1/student/ticket", { ticket: en.ticket, verifier: en.verifier }))
                     .body.error, "invalid_ticket", "an account-page ticket is not for the student page");

        const page = await s.call("GET", "/hesap");
        assert.match(page.body, /data-provider="google"/);
        assert.match(page.body, /data-provider="github"/);
        assert.equal((await s.call("GET", "/v1/oauth/google/start?challenge=" + "a".repeat(43) + "&return=fiyat"))
                     .status, 400, "only places that take a ticket");
    });

    test("cancelled, unverified, expired and switched off", async () => {
        const { s, world } = social();
        assert.equal((await webSignIn(s, "google", "app", { code: null })).error, "cancelled");

        world.google.email_verified = false;
        assert.equal((await webSignIn(s, "google", "app")).error, "email_unverified");
        world.google.email_verified = "true";
        assert.equal((await webSignIn(s, "google", "app")).error, null, "Apple-style \"true\" counts");

        world.down = true;
        assert.equal((await webSignIn(s, "google", "app")).error, "provider_failed");
        world.down = false;

        // a state works once, at its own provider, for STATE_TTL
        const challenge = await sha256Base64Url("v".repeat(43));
        const state = async () => new URL((await s.call("GET",
            `/v1/oauth/google/start?challenge=${challenge}&return=app`)).headers.get("location")!).searchParams.get("state")!;
        const used = await state();
        assert.equal((await s.call("GET", `/v1/oauth/google/callback?code=good-code&state=${used}`)).status, 302);
        const reused = await s.call("GET", `/v1/oauth/google/callback?code=good-code&state=${used}`);
        assert.equal(reused.status, 400);
        assert.match(reused.body, /süresi doldu/);
        assert.equal((await s.call("GET", `/v1/oauth/github/callback?code=good-code&state=${await state()}`)).status, 400);
        const old = await state();
        s.clock.t += STATE_TTL + 1;
        assert.equal((await s.call("GET", `/v1/oauth/google/callback?code=good-code&state=${old}`)).status, 400);
        assert.equal((await s.call("GET", "/v1/oauth/google/callback?code=good-code")).status, 400);

        for (const query of [`challenge=short&return=app`, `challenge=${challenge}&return=elsewhere`,
                             `challenge=${challenge}&return=toString`, `return=app`]) {
            const r = await s.call("GET", `/v1/oauth/google/start?${query}`);
            assert.equal(r.status, 400, query);
            assert.equal(r.body.error, "bad_request");
        }

        const off = setup();
        const app = await off.call("GET", `/v1/oauth/google/start?challenge=${challenge}&return=app`);
        assert.equal(app.headers.get("location"), "netloom://auth?error=provider_disabled");
        const web = await off.call("GET", `/v1/oauth/github/start?challenge=${challenge}&return=ogrenci`);
        assert.equal(web.headers.get("location"), "https://license.test/ogrenci#error=provider_disabled");
        assert.equal((await off.call("GET", "/v1/oauth/apple/start")).status, 404);
    });

    test("the student licence through Google", async () => {
        const { s, world } = social();
        world.google.email = "ada@ogr.uni.edu.tr";

        const r = await webSignIn(s, "google", "ogrenci");
        assert.match(r.location, /^https:\/\/license\.test\/ogrenci#ticket=nlt_/);
        const granted = await s.call("POST", "/v1/student/ticket", { ticket: r.ticket, verifier: r.verifier });
        assert.equal(granted.status, 200, JSON.stringify(granted.body));
        assert.equal(granted.body.status, "granted");
        assert.equal(granted.body.email, "ada@ogr.uni.edu.tr");
        assert.equal(s.db.dump("identities").length, 0, "the page only borrows the verified address");

        world.google.email = "ada@gmail.com";
        world.google.sub = "g-2";
        const other = await webSignIn(s, "google", "student");
        assert.match(other.location, /^https:\/\/license\.test\/student#ticket=/);
        assert.equal((await s.call("POST", "/v1/student/ticket", { ticket: other.ticket, verifier: other.verifier }))
                     .body.error, "not_academic");
    });

    test("a master key through GitHub", async () => {
        const { s } = social();
        const [key] = await seed(s, ["friend-1"]);
        const r = await webSignIn(s, "github", "anahtar");
        assert.match(r.location, /^https:\/\/license\.test\/anahtar#ticket=/);

        // a mistyped key does not use the ticket up
        assert.equal((await s.call("POST", "/v1/master/ticket", { key: newKey(), ticket: r.ticket, verifier: r.verifier }))
                     .body.error, "invalid_key");
        const bound = await s.call("POST", "/v1/master/ticket", { key, ticket: r.ticket, verifier: r.verifier });
        assert.deepEqual(bound.body, { status: "bound", email: "ada@example.com", plan: "master" });

        const app = await webSignIn(s, "github", "app");
        const signedIn = await s.call("POST", "/v1/auth/ticket", { ticket: app.ticket, verifier: app.verifier });
        assert.equal(signedIn.body.account.plan, "master");
    });

    test("PUBLIC_URL and the rate limit", async () => {
        const { s } = social({ PUBLIC_URL: "https://netloom-license.example.workers.dev/" });
        const r = await webSignIn(s, "google", "key");
        assert.equal(r.authorize.searchParams.get("redirect_uri"),
                     "https://netloom-license.example.workers.dev/v1/oauth/google/callback");
        assert.match(r.location, /^https:\/\/netloom-license\.example\.workers\.dev\/key#ticket=/);

        const plain = social({ PUBLIC_URL: "http://evil.example" });
        const fallback = await webSignIn(plain.s, "google", "app");
        assert.equal(fallback.authorize.searchParams.get("redirect_uri"), "https://license.test/v1/oauth/google/callback");

        const challenge = await sha256Base64Url("v".repeat(43));
        let last = "";

        for (let i = 0; i < 31; i++) {
            last = (await s.call("GET", `/v1/oauth/github/start?challenge=${challenge}&return=app`)).headers
                .get("location")!;
        }

        assert.equal(last, "netloom://auth?error=rate_limited");
    });
});

// MARK: - Sign in with Apple

async function appleToken(claims: Record<string, unknown>, now: number, key = rsa.privateKey): Promise<string> {
    return signJwt({ iss: "https://appleid.apple.com", aud: APPLE_ID, sub: "a-1", email: "ada@example.com",
                     email_verified: "true", iat: now, exp: now + 600, ...claims }, key);
}

async function apple(s: Setup, claims: Record<string, unknown> = {}, body: Record<string, unknown> = {}) {
    const nonce = base64UrlEncode(randomBytes(24));
    const token = await appleToken({ nonce: await sha256Hex(nonce), ...claims }, s.clock.t);
    return s.call("POST", "/v1/auth/apple", { identity_token: token, authorization_code: "apple-code", nonce,
                                              device: "iPad", ...body });
}

describe("Sign in with Apple", () => {
    test("switched off without its settings", async () => {
        const s = setup();
        const r = await s.call("POST", "/v1/auth/apple", { identity_token: "x", nonce: "y".repeat(20) });
        assert.equal(r.status, 404);
        assert.equal(r.body.error, "provider_disabled");
        assert.deepEqual((await s.call("GET", "/v1/providers")).body,
                         { email: true, apple: false, google: false, github: false });

        const partly = setup({ APPLE_CLIENT_ID: APPLE_ID, APPLE_TEAM_ID: TEAM });
        assert.equal((await partly.call("GET", "/v1/providers")).body.apple, false);
        assert.equal((await setup({}, { mailer: "none" }).call("GET", "/v1/providers")).body.email, false);
        assert.deepEqual((await social().s.call("GET", "/v1/providers")).body,
                         { email: true, apple: true, google: true, github: true });
    });

    test("signing in, then deletion revokes at Apple", async () => {
        const { s, world } = social();
        const r = await apple(s);
        assert.equal(r.status, 200, JSON.stringify(r.body));
        assert.equal(r.body.account.email, "ada@example.com");
        assert.equal(r.body.account.plan, "free");

        const [identity] = s.db.dump("identities");
        assert.equal(identity.provider, "apple");
        assert.equal(identity.subject, "a-1");
        assert.ok(identity.apple_refresh && !String(identity.apple_refresh).includes("apple-refresh-1"),
                  "the refresh token is stored encrypted");
        assert.equal(await openText(PEPPER, "apple-refresh", String(identity.apple_refresh)), "apple-refresh-1");
        assert.equal(await openText("another-pepper-0123456789", "apple-refresh", String(identity.apple_refresh)), null);
        assert.equal(s.db.dump("sessions")[0].device, "iPad");

        // later sign-ins may come without the address
        const again = await apple(s, { email: undefined, email_verified: undefined }, { authorization_code: undefined });
        assert.equal(again.body.account.email, "ada@example.com");

        const deleted = await s.call("POST", "/v1/account/delete", {}, s.bearer(r.body.session));
        assert.equal(deleted.status, 200);
        assert.deepEqual(world.revoked, ["apple-refresh-1"]);
        assert.equal(s.db.dump("identities").length, 0);
        assert.equal(s.db.dump("accounts").length, 0);
        assert.equal(s.db.dump("sessions").length, 0);
    });

    test("nonce, audience, signature and the address", async () => {
        const { s, world } = social();

        for (const [claims, why] of [[{ nonce: "0".repeat(64) }, "nonce"], [{ aud: "com.example.other" }, "audience"],
                                     [{ iss: "https://accounts.google.com" }, "issuer"],
                                     [{ exp: s.clock.t - 600 }, "expired"]] as const) {
            const r = await apple(s, claims);
            assert.equal(r.status, 401, why);
            assert.equal(r.body.error, "invalid_token", why);
        }

        const nonce = base64UrlEncode(randomBytes(24));
        const forged = await appleToken({ nonce: await sha256Hex(nonce) }, s.clock.t, other.privateKey);
        assert.equal((await s.call("POST", "/v1/auth/apple", { identity_token: forged, nonce })).status, 401);
        assert.equal((await s.call("POST", "/v1/auth/apple", { identity_token: forged, nonce: "short" })).body.error,
                     "invalid_token");

        const noEmail = await apple(s, { sub: "a-9", email: undefined });
        assert.equal(noEmail.status, 400);
        assert.equal(noEmail.body.error, "email_required");

        // Apple's token endpoint failing does not stop the sign-in
        world.apple.tokenFails = true;
        const r = await apple(s, { sub: "a-2", email: "bob@example.com" });
        assert.equal(r.status, 200);
        assert.equal(s.db.dump("identities")[0].apple_refresh, null);

        world.down = true;
        assert.equal((await apple(s, { sub: "a-3", email: "eve@example.com" })).status, 200,
                     "the keys are cached for an hour");
    });

    test("Hide My Email stays a separate account", async () => {
        const { s } = social();
        await s.signIn("ada@example.com");
        const r = await apple(s, { email: "x1y2z3@privaterelay.appleid.com" });
        assert.equal(r.body.account.email, "x1y2z3@privaterelay.appleid.com");
        assert.equal(s.db.dump("accounts").length, 2);
    });
});

test("clean-up of sign-ins and tickets", async () => {
    const { s } = social();
    await webSignIn(s, "google", "app");
    const challenge = await sha256Base64Url("v".repeat(43));
    await s.call("GET", `/v1/oauth/google/start?challenge=${challenge}&return=app`);
    assert.equal(s.db.dump("oauth_states").length, 1);
    assert.equal(s.db.dump("login_tickets").length, 1);

    await cleanup(s.db, s.clock.t + STATE_TTL + 1);
    assert.equal(s.db.dump("oauth_states").length, 0);
    assert.equal(s.db.dump("login_tickets").length, 0);
});
