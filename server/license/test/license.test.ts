// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// End-to-end tests of the Worker's handler on an in-memory D1 (node:sqlite), a fake clock and a
// fake mailer. Run: npm test (Node 24 runs the TypeScript directly).

import assert from "node:assert/strict";
import { describe, test } from "node:test";
import { isAcademicDomain, parseDomainList } from "../src/academic.ts";
import { CODE_TTL, MAX_SESSIONS, RENEW_WINDOW, STUDENT_TERM, TOKEN_TTL, cleanup, handle,
         normalizeEmail } from "../src/app.ts";
import { base64UrlEncode, randomCode, timingSafeEqual, verifyToken } from "../src/crypto.ts";
import { codeMail, mailerFromEnv, parseFrom } from "../src/mail.ts";
import type { MailMessage } from "../src/mail.ts";
import type { Env } from "../src/types.ts";
import { SqliteD1 } from "./d1-sqlite.ts";

const pair = await crypto.subtle.generateKey({ name: "Ed25519" }, true, ["sign", "verify"]) as CryptoKeyPair;
const SIGNING_KEY = Buffer.from(await crypto.subtle.exportKey("pkcs8", pair.privateKey)).toString("base64");
const PUBLIC_KEY = base64UrlEncode(await crypto.subtle.exportKey("raw", pair.publicKey) as ArrayBuffer);
const PEPPER = "test-pepper-0123456789abcdef";
const ADMIN = "admin-token-0123456789abcdef";
const T0 = 1_800_000_000;

interface Call {
    status: number;
    body: any;
    headers: Headers;
}

function setup(vars: Partial<Env> = {}, options: { mailer?: "ok" | "fail" | "none" } = {}) {
    const db = new SqliteD1();
    const env: Env = { DB: db, LICENSE_SIGNING_KEY: SIGNING_KEY, OTP_PEPPER: PEPPER, ...vars };
    const clock = { t: T0 };
    const mail: MailMessage[] = [];
    const mode = options.mailer ?? "ok";
    const mailer = mode === "none" ? null : {
        async send(message: MailMessage) {
            if (mode === "fail") {
                throw new Error("provider down");
            }

            mail.push(message);
        },
    };
    let ip = "203.0.113.5";

    async function call(method: string, path: string, body?: unknown, headers: Record<string, string> = {}):
        Promise<Call> {
        const request = new Request(`https://license.test${path}`, {
            method,
            headers: { "content-type": "application/json", "cf-connecting-ip": ip, ...headers },
            body: body === undefined ? undefined : typeof body === "string" ? body : JSON.stringify(body),
        });
        const response = await handle(request, env, { now: () => clock.t, mailer });
        const text = await response.text();
        let parsed: unknown = text;

        try {
            parsed = JSON.parse(text);
        } catch {
            // HTML
        }

        return { status: response.status, body: parsed, headers: response.headers };
    }

    function lastCode(): string {
        const message = mail.at(-1);
        assert.ok(message, "no email was sent");
        const match = /\b(\d{6})\b/.exec(message.text);
        assert.ok(match, "no code in the email");
        return match[1];
    }

    async function signIn(email: string, device = "iPad"): Promise<Call> {
        const start = await call("POST", "/v1/auth/start", { email });
        assert.equal(start.status, 200, JSON.stringify(start.body));
        const verify = await call("POST", "/v1/auth/verify", { email, code: lastCode(), device });
        assert.equal(verify.status, 200, JSON.stringify(verify.body));
        return verify;
    }

    async function student(email: string): Promise<Call> {
        const start = await call("POST", "/v1/student/start", { email });
        assert.equal(start.status, 200, JSON.stringify(start.body));
        return call("POST", "/v1/student/verify", { email, code: lastCode() });
    }

    const bearer = (session: string) => ({ authorization: `Bearer ${session}` });
    const setIp = (value: string) => { ip = value; };

    return { db, env, clock, mail, call, lastCode, signIn, student, bearer, setIp };
}

/** A wrong code that is surely not `code`. */
const wrong = (code: string) => String((Number(code) + 1) % 1_000_000).padStart(6, "0");

describe("helpers", () => {
    test("school domains", () => {
        for (const d of ["metu.edu.tr", "ogr.iu.edu.tr", "mit.edu", "cs.stanford.edu", "ox.ac.uk", "u-tokyo.ac.jp",
                         "unimelb.edu.au"]) {
            assert.equal(isAcademicDomain(d), true, d);
        }

        for (const d of ["gmail.com", "edu.tr", "ac.uk", "edu", "school.com", "edu.example.com", "ac.example.org",
                         "", "a..edu"]) {
            assert.equal(isAcademicDomain(d), false, d);
        }

        assert.equal(isAcademicDomain("tum.de", parseDomainList("tum.de, @ethz.ch")), true);
        assert.equal(isAcademicDomain("mytum.de", parseDomainList("tum.de")), false);
        assert.equal(isAcademicDomain("in.tum.de", parseDomainList("tum.de")), true);
        assert.equal(isAcademicDomain("ethz.ch", parseDomainList("tum.de, @ethz.ch")), true);
        assert.equal(isAcademicDomain("alumni.mit.edu", [], parseDomainList("alumni.mit.edu")), false);
        assert.equal(isAcademicDomain("mit.edu", [], parseDomainList("alumni.mit.edu")), true);
    });

    test("email addresses", () => {
        assert.equal(normalizeEmail("  Ada@Example.COM "), "ada@example.com");
        assert.equal(normalizeEmail("a.b+c@ogr.uni.edu.tr"), "a.b+c@ogr.uni.edu.tr");

        for (const bad of ["", "ada", "ada@", "@x.com", "a@b", "a b@c.com", "a@@b.com", "a..b@c.com", "<a@b.com>",
                           "a@b.c", 42, null, "x".repeat(65) + "@a.com"]) {
            assert.equal(normalizeEmail(bad), null, String(bad));
        }
    });

    test("codes and comparison", () => {
        const seen = new Set<string>();

        for (let i = 0; i < 2000; i++) {
            const code = randomCode();
            assert.match(code, /^\d{6}$/);
            seen.add(code);
        }

        assert.ok(seen.size > 1990);
        assert.equal(timingSafeEqual("abc", "abc"), true);
        assert.equal(timingSafeEqual("abc", "abd"), false);
        assert.equal(timingSafeEqual("abc", "abcd"), false);
        assert.equal(timingSafeEqual("", ""), true);
    });

    test("mail", () => {
        assert.deepEqual(parseFrom("Netloom <code@netloom.app>"), { name: "Netloom", email: "code@netloom.app" });
        assert.deepEqual(parseFrom("code@netloom.app"), { name: "Netloom", email: "code@netloom.app" });

        const tr = codeMail("tr", "app", "012345");
        assert.match(tr.subject, /giriş kodun: 012345/);
        assert.match(tr.text, /012345/);
        assert.match(codeMail("en", "student", "999999").subject, /student/);

        const db = new SqliteD1();
        assert.equal(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "log" }), null, "log needs DEV_MODE");
        assert.ok(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "log", DEV_MODE: "1" }));
        assert.equal(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "resend", MAIL_FROM: "a@b.com" }), null, "no key");
        assert.ok(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "resend", MAIL_FROM: "a@b.com", RESEND_API_KEY: "k" }));
        assert.equal(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "cloudflare", MAIL_FROM: "a@b.com" }), null);
        assert.equal(mailerFromEnv({ DB: db, EMAIL_PROVIDER: "other", MAIL_FROM: "a@b.com" }), null);
    });
});

describe("server", () => {
    test("health, keys and configuration", async () => {
        const s = setup();
        assert.equal((await s.call("GET", "/v1/health")).status, 200);

        const keys = await s.call("GET", "/v1/keys");
        assert.equal(keys.status, 200);
        assert.equal(keys.body.keys[0].x, PUBLIC_KEY);
        assert.match(keys.body.keys[0].kid, /^[0-9a-f]{16}$/);

        assert.equal((await s.call("GET", "/nope")).status, 404);
        assert.equal((await s.call("GET", "/v1/auth/start")).status, 404);

        const bare = setup({ LICENSE_SIGNING_KEY: undefined });
        assert.equal((await bare.call("POST", "/v1/auth/start", { email: "a@b.com" })).body.error,
                     "server_not_configured");
        const weak = setup({ OTP_PEPPER: "short" });
        assert.equal((await weak.call("GET", "/v1/keys")).status, 503);
    });

    test("request checks", async () => {
        const s = setup();
        const r1 = await s.call("POST", "/v1/auth/start", { email: "a@b.com" }, { "content-type": "text/plain" });
        assert.equal(r1.status, 415);
        assert.equal((await s.call("POST", "/v1/auth/start", "not json")).status, 400);
        assert.equal((await s.call("POST", "/v1/auth/start", "[1]")).status, 400);
        assert.equal((await s.call("POST", "/v1/auth/start", { email: "x".repeat(5000) })).status, 413);
        assert.equal((await s.call("POST", "/v1/auth/start", { email: "nope" })).body.error, "invalid_email");
    });

    test("sign in, offline token, refresh, sign out", async () => {
        const s = setup();
        const start = await s.call("POST", "/v1/auth/start", { email: "Ada@Example.com", lang: "tr" });
        assert.equal(start.status, 200);
        assert.deepEqual(start.body, { ok: true, expires_in: CODE_TTL, resend_after: 60 });
        assert.equal(s.mail.length, 1);
        assert.equal(s.mail[0].to, "ada@example.com");
        assert.match(s.mail[0].subject, /giriş kodun/);

        const code = s.lastCode();
        const verify = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: code.slice(0, 3)
                                                                 + " " + code.slice(3), device: "iPad\u0007 Pro" });
        assert.equal(verify.status, 200, JSON.stringify(verify.body));
        assert.match(verify.body.session, /^nls_[A-Za-z0-9_-]{43}$/);
        assert.deepEqual(verify.body.account, { email: "ada@example.com", plan: "free", until: null,
                                                student_until: null, student_years: 0 });

        const claims = await verifyToken(verify.body.license, PUBLIC_KEY);
        assert.ok(claims);
        assert.equal(claims.plan, "free");
        assert.equal(claims.email, "ada@example.com");
        assert.equal(claims.iat, T0);
        assert.equal(claims.exp, T0 + TOKEN_TTL);
        const [head, payload, signature] = verify.body.license.split(".");
        const flipped = (signature[0] === "A" ? "B" : "A") + signature.slice(1);
        assert.equal(await verifyToken(`${head}.${payload}.${flipped}`, PUBLIC_KEY), null);
        const forged = base64UrlEncode(new TextEncoder().encode(JSON.stringify({ ...claims, plan: "pro" })));
        assert.equal(await verifyToken(`${head}.${forged}.${signature}`, PUBLIC_KEY), null);

        // the code works once
        const again = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code });
        assert.equal(again.body.error, "invalid_code");

        // the session and the code are stored hashed, the device name cleaned
        const sessions = s.db.dump("sessions");
        assert.equal(sessions.length, 1);
        assert.notEqual(sessions[0].token_hash, verify.body.session);
        assert.equal(sessions[0].device, "iPad Pro");
        assert.equal(s.db.dump("otp_codes").length, 0);

        s.clock.t += 86400;
        const refresh = await s.call("POST", "/v1/license/refresh", {}, s.bearer(verify.body.session));
        assert.equal(refresh.status, 200);
        assert.equal((await verifyToken(refresh.body.license, PUBLIC_KEY))!.exp, T0 + 86400 + TOKEN_TTL);

        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer("nls_" + "x".repeat(43)))).status,
                     401);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer("garbage"))).status, 401);
        assert.equal((await s.call("POST", "/v1/license/refresh", {})).status, 401);

        assert.equal((await s.call("POST", "/v1/account/logout", {}, s.bearer(verify.body.session))).status, 200);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer(verify.body.session))).status, 401);
        assert.equal(s.db.dump("accounts").length, 1, "signing out keeps the account");
    });

    test("nothing about unverified addresses or IPs is stored in the clear", async () => {
        const s = setup();
        await s.call("POST", "/v1/auth/start", { email: "secret@example.com" });

        const stored = JSON.stringify([s.db.dump("otp_codes"), s.db.dump("rate_limits"), s.db.dump("accounts")]);
        assert.ok(!stored.includes("secret@example.com"));
        assert.ok(!stored.includes("203.0.113.5"));
        assert.ok(!stored.includes(s.lastCode()));
        assert.equal(s.db.dump("accounts").length, 0, "no account before the code is right");
    });

    test("same answer for new and known addresses", async () => {
        const s = setup();
        await s.signIn("known@example.com");
        s.clock.t += 61;
        const known = await s.call("POST", "/v1/auth/start", { email: "known@example.com" });
        const unknown = await s.call("POST", "/v1/auth/start", { email: "unknown@example.com" });
        assert.equal(known.status, unknown.status);
        assert.deepEqual(known.body, unknown.body);
    });

    test("wrong codes, attempts and expiry", async () => {
        const s = setup();
        await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        const code = s.lastCode();

        for (let left = 4; left >= 1; left--) {
            const r = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: wrong(code) });
            assert.equal(r.status, 400);
            assert.equal(r.body.attempts_left, left);
        }

        const fifth = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: wrong(code) });
        assert.equal(fifth.body.error, "too_many_attempts");
        const right = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code });
        assert.equal(right.status, 400, "the code is gone after five wrong tries");

        s.clock.t += 61;
        await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        const fresh = s.lastCode();
        s.clock.t += CODE_TTL;
        const late = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: fresh });
        assert.equal(late.body.error, "code_expired");

        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: "12345" })).body.error,
                     "invalid_code");
        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "never@example.com", code: "123456" }))
                     .body.error, "invalid_code");
    });

    test("a new code replaces the old one; cooldown", async () => {
        const s = setup();
        await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        const first = s.lastCode();

        s.clock.t += 30;
        const early = await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        assert.equal(early.status, 429);
        assert.equal(early.body.error, "cooldown");
        assert.equal(early.body.retry_after, 30);
        assert.equal(early.headers.get("retry-after"), "30");
        assert.equal(s.mail.length, 1);

        s.clock.t += 31;
        await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        const second = s.lastCode();

        if (first !== second) {
            const old = await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: first });
            assert.equal(old.body.error, "invalid_code");
        }

        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "ada@example.com", code: second })).status,
                     200);
    });

    test("rate limits per address and per IP", async () => {
        const s = setup();

        for (let i = 0; i < 6; i++) {
            assert.equal((await s.call("POST", "/v1/auth/start", { email: "ada@example.com" })).status, 200);
            s.clock.t += 61;
        }

        const seventh = await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        assert.equal(seventh.body.error, "rate_limited");
        assert.ok(seventh.body.retry_after > 0 && seventh.body.retry_after <= 3600);

        s.clock.t += 3600;
        assert.equal((await s.call("POST", "/v1/auth/start", { email: "ada@example.com" })).status, 200);

        const t = setup();

        for (let i = 0; i < 20; i++) {
            assert.equal((await t.call("POST", "/v1/auth/start", { email: `u${i}@example.com` })).status, 200);
        }

        assert.equal((await t.call("POST", "/v1/auth/start", { email: "u20@example.com" })).body.error,
                     "rate_limited");
        t.setIp("198.51.100.7");
        assert.equal((await t.call("POST", "/v1/auth/start", { email: "u20@example.com" })).status, 200);
    });

    test("verify attempts are limited per IP", async () => {
        const s = setup();

        for (let i = 0; i < 60; i++) {
            await s.call("POST", "/v1/auth/verify", { email: `u${i}@example.com`, code: "123456" });
        }

        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "x@example.com", code: "123456" })).body.error,
                     "rate_limited");
    });

    test("mail problems", async () => {
        const failing = setup({}, { mailer: "fail" });
        const r = await failing.call("POST", "/v1/auth/start", { email: "ada@example.com" });
        assert.equal(r.status, 502);
        assert.equal(r.body.error, "mail_failed");
        assert.equal(failing.db.dump("otp_codes").length, 0, "no code is left behind, so no cooldown either");

        const none = setup({}, { mailer: "none" });
        assert.equal((await none.call("POST", "/v1/auth/start", { email: "ada@example.com" })).body.error,
                     "mail_unavailable");
    });

    test("App Review account", async () => {
        const s = setup({ REVIEW_EMAIL: "Review@Netloom.test", REVIEW_CODE: "246810" }, { mailer: "none" });
        assert.equal((await s.call("POST", "/v1/auth/start", { email: "review@netloom.test" })).status, 200);
        const wrongTry = await s.call("POST", "/v1/auth/verify", { email: "review@netloom.test", code: "111111" });
        assert.equal(wrongTry.body.error, "invalid_code");
        const ok = await s.call("POST", "/v1/auth/verify", { email: "review@netloom.test", code: "246810" });
        assert.equal(ok.status, 200);

        // the review code never works for other addresses or for the student page
        assert.equal((await s.call("POST", "/v1/auth/start", { email: "other@netloom.test" })).body.error,
                     "mail_unavailable");
        const bad = setup({ REVIEW_EMAIL: "review@netloom.test", REVIEW_CODE: "12ab" }, { mailer: "none" });
        assert.equal((await bad.call("POST", "/v1/auth/start", { email: "review@netloom.test" })).body.error,
                     "mail_unavailable");
    });

    test("at most MAX_SESSIONS sessions per account", async () => {
        const s = setup();
        const sessions: string[] = [];

        for (let i = 0; i <= MAX_SESSIONS; i++) {
            sessions.push((await s.signIn("ada@example.com", `device ${i}`)).body.session);
            s.clock.t += 700;
        }

        assert.equal(s.db.dump("sessions").length, MAX_SESSIONS);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer(sessions[0]))).status, 401);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer(sessions[1]))).status, 200);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer(sessions.at(-1)!))).status, 200);
    });

    test("deleting the account", async () => {
        const s = setup();
        const one = (await s.signIn("ada@example.com")).body.session;
        s.clock.t += 61;
        const two = (await s.signIn("ada@example.com")).body.session;
        await s.signIn("bob@example.com");

        const r = await s.call("POST", "/v1/account/delete", {}, s.bearer(one));
        assert.equal(r.status, 200);
        assert.equal((await s.call("POST", "/v1/license/refresh", {}, s.bearer(two))).status, 401);
        assert.deepEqual(s.db.dump("accounts").map((a) => a.email), ["bob@example.com"]);
        assert.equal(s.db.dump("sessions").length, 1);
        assert.equal((await s.call("POST", "/v1/account/delete", {}, s.bearer(one))).status, 401);
    });
});

describe("student licence", () => {
    test("only school addresses, and no mail for others", async () => {
        const s = setup();
        const r = await s.call("POST", "/v1/student/start", { email: "ada@gmail.com" });
        assert.equal(r.body.error, "not_academic");
        assert.equal(s.mail.length, 0);
        assert.equal((await s.call("POST", "/v1/student/verify", { email: "ada@gmail.com", code: "123456" }))
                     .body.error, "not_academic");

        const extra = setup({ ACADEMIC_EXTRA: "tum.de" });
        assert.equal((await extra.call("POST", "/v1/student/start", { email: "ada@tum.de" })).status, 200);
        const blocked = setup({ ACADEMIC_BLOCKED: "alumni.example.edu" });
        assert.equal((await blocked.call("POST", "/v1/student/start", { email: "ada@alumni.example.edu" }))
                     .body.error, "not_academic");
    });

    test("signing in to the app never grants the student licence", async () => {
        const s = setup();
        const r = await s.signIn("ada@ogr.uni.edu.tr");
        assert.equal(r.body.account.plan, "free");
        assert.equal((await verifyToken(r.body.license, PUBLIC_KEY))!.plan, "free");

        // an app code does not work on the student page, and the other way round
        s.clock.t += 61;
        await s.call("POST", "/v1/auth/start", { email: "ada@ogr.uni.edu.tr" });
        const appCode = s.lastCode();
        assert.equal((await s.call("POST", "/v1/student/verify", { email: "ada@ogr.uni.edu.tr", code: appCode }))
                     .body.error, "invalid_code");

        await s.call("POST", "/v1/student/start", { email: "ada@ogr.uni.edu.tr" });
        const studentCode = s.lastCode();
        assert.match(s.mail.at(-1)!.subject, /student/);
        assert.equal((await s.call("POST", "/v1/auth/verify", { email: "ada@ogr.uni.edu.tr", code: studentCode }))
                     .status, 400);
    });

    test("grant, offline token, renewal and the yearly cap", async () => {
        const s = setup({ STUDENT_MAX_YEARS: "2" });
        const session = (await s.signIn("ada@ogr.uni.edu.tr")).body.session;

        const granted = await s.student("ada@ogr.uni.edu.tr");
        assert.equal(granted.status, 200, JSON.stringify(granted.body));
        assert.equal(granted.body.status, "granted");
        assert.equal(granted.body.until, s.clock.t + STUDENT_TERM);
        assert.equal(granted.body.years, 1);
        const until = granted.body.until;

        // the app sees it on its next refresh
        const refresh = await s.call("POST", "/v1/license/refresh", {}, s.bearer(session));
        assert.equal(refresh.body.account.plan, "student");
        const claims = await verifyToken(refresh.body.license, PUBLIC_KEY);
        assert.equal(claims!.plan, "student");
        assert.equal(claims!.until, until);
        assert.equal(claims!.exp, s.clock.t + TOKEN_TTL);

        // too early to renew
        s.clock.t += 61;
        const early = await s.student("ada@ogr.uni.edu.tr");
        assert.equal(early.body.status, "active");
        assert.equal(early.body.until, until);

        // near the end the token never outlives the licence
        s.clock.t = until - 10 * 86400;
        const late = await s.call("POST", "/v1/license/refresh", {}, s.bearer(session));
        assert.equal((await verifyToken(late.body.license, PUBLIC_KEY))!.exp, until);

        // renewal in the last 30 days adds a year to the end
        assert.ok(until - s.clock.t <= RENEW_WINDOW);
        const renewed = await s.student("ada@ogr.uni.edu.tr");
        assert.equal(renewed.body.status, "granted");
        assert.equal(renewed.body.until, until + STUDENT_TERM);
        assert.equal(renewed.body.years, 2);

        // after it ends the plan is free again, and the cap stops a third year
        s.clock.t = until + STUDENT_TERM + 1;
        const after = await s.call("POST", "/v1/license/refresh", {}, s.bearer(session));
        assert.equal(after.body.account.plan, "free");
        const capped = await s.student("ada@ogr.uni.edu.tr");
        assert.equal(capped.status, 403);
        assert.equal(capped.body.error, "student_limit");
    });

    test("the student page", async () => {
        const s = setup();

        for (const [path, lang] of [["/ogrenci", "tr"], ["/student", "en"]]) {
            const r = await s.call("GET", path);
            assert.equal(r.status, 200);
            assert.match(r.headers.get("content-type")!, /text\/html/);
            const csp = r.headers.get("content-security-policy")!;
            const nonce = /'nonce-([A-Za-z0-9_-]+)'/.exec(csp)![1];
            assert.ok(r.body.includes(`<script nonce="${nonce}">`));
            assert.ok(r.body.includes(`<html lang="${lang}">`));
            assert.match(csp, /frame-ancestors 'none'/);
        }

        const a = await s.call("GET", "/ogrenci");
        const b = await s.call("GET", "/ogrenci");
        assert.notEqual(a.headers.get("content-security-policy"), b.headers.get("content-security-policy"));
    });
});

describe("admin", () => {
    test("switched off without ADMIN_TOKEN", async () => {
        const s = setup();
        const r = await s.call("POST", "/v1/admin/grant", { email: "a@b.com", plan: "pro" },
                               { authorization: "Bearer anything" });
        assert.equal(r.status, 404);
        const short = setup({ ADMIN_TOKEN: "short" });
        assert.equal((await short.call("POST", "/v1/admin/grant", { email: "a@b.com", plan: "pro" },
                                       { authorization: "Bearer short" })).status, 404);
    });

    test("lifetime Pro for a web sale, then back to free", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN });
        const admin = { authorization: `Bearer ${ADMIN}` };

        assert.equal((await s.call("POST", "/v1/admin/grant", { email: "ada@example.com", plan: "pro" },
                                   { authorization: "Bearer wrong-token-0123456789abc" })).status, 401);
        assert.equal((await s.call("POST", "/v1/admin/grant", { email: "ada@example.com", plan: "gold" }, admin))
                     .status, 400);

        const grant = await s.call("POST", "/v1/admin/grant", { email: "Ada@Example.com", plan: "pro", source: "web" },
                                   admin);
        assert.equal(grant.status, 200, JSON.stringify(grant.body));
        assert.equal(grant.body.account.plan, "pro");
        assert.equal(grant.body.account.pro_source, "web");

        // the buyer signs in later and gets Pro
        const r = await s.signIn("ada@example.com");
        assert.equal(r.body.account.plan, "pro");
        const claims = await verifyToken(r.body.license, PUBLIC_KEY);
        assert.equal(claims!.plan, "pro");
        assert.equal(claims!.until, null);

        const info = await s.call("GET", "/v1/admin/account?email=ada@example.com", undefined, admin);
        assert.equal(info.body.sessions, 1);
        assert.equal((await s.call("GET", "/v1/admin/account?email=nobody@example.com", undefined, admin)).status,
                     404);

        const back = await s.call("POST", "/v1/admin/grant", { email: "ada@example.com", plan: "free" }, admin);
        assert.equal(back.body.account.plan, "free");
        assert.equal(back.body.account.pro_source, null);
    });

    test("reset the student years", async () => {
        const s = setup({ ADMIN_TOKEN: ADMIN, STUDENT_MAX_YEARS: "1" });
        await s.student("ada@uni.edu");
        const admin = { authorization: `Bearer ${ADMIN}` };
        const r = await s.call("POST", "/v1/admin/grant", { email: "ada@uni.edu", plan: "free", reset_student: true },
                               admin);
        assert.equal(r.body.account.student_years, 0);
        assert.equal(r.body.account.student_until, null);
        s.clock.t += 61;
        assert.equal((await s.student("ada@uni.edu")).body.status, "granted");
    });
});

test("daily clean-up", async () => {
    const s = setup();
    await s.call("POST", "/v1/auth/start", { email: "ada@example.com" });
    await s.signIn("bob@example.com");
    assert.equal(s.db.dump("otp_codes").length, 1);

    await cleanup(s.db, T0 + CODE_TTL + 1);
    assert.equal(s.db.dump("otp_codes").length, 0);
    assert.ok(s.db.dump("rate_limits").length > 0);
    assert.equal(s.db.dump("sessions").length, 1);

    await cleanup(s.db, T0 + 401 * 86400);
    assert.equal(s.db.dump("rate_limits").length, 0);
    assert.equal(s.db.dump("sessions").length, 0);
});
