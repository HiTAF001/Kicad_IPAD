// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// What the tests share: a signing key, an in-memory D1 (node:sqlite), a fake clock, a fake mailer
// and a call() that goes through the Worker's handler.

import assert from "node:assert/strict";
import { handle } from "../src/app.ts";
import { base64UrlEncode } from "../src/crypto.ts";
import type { Fetch } from "../src/jwt.ts";
import type { MailMessage } from "../src/mail.ts";
import type { Env } from "../src/types.ts";
import { SqliteD1 } from "./d1-sqlite.ts";

const pair = await crypto.subtle.generateKey({ name: "Ed25519" }, true, ["sign", "verify"]) as CryptoKeyPair;
export const SIGNING_KEY = Buffer.from(await crypto.subtle.exportKey("pkcs8", pair.privateKey)).toString("base64");
export const PUBLIC_KEY = base64UrlEncode(await crypto.subtle.exportKey("raw", pair.publicKey) as ArrayBuffer);
export const PEPPER = "test-pepper-0123456789abcdef";
export const ADMIN = "admin-token-0123456789abcdef";
export const T0 = 1_800_000_000;

export interface Call {
    status: number;
    body: any;
    headers: Headers;
}

export interface SetupOptions {
    mailer?: "ok" | "fail" | "none";
    /** the providers' side of sign-in; outgoing requests fail without it */
    fetch?: Fetch;
}

export function setup(vars: Partial<Env> = {}, options: SetupOptions = {}) {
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
    const fetch: Fetch = options.fetch ?? (async () => {
        throw new Error("no network in the tests");
    });
    let ip = "203.0.113.5";

    async function call(method: string, path: string, body?: unknown, headers: Record<string, string> = {}):
        Promise<Call> {
        const request = new Request(`https://license.test${path}`, {
            method,
            headers: { "content-type": "application/json", "cf-connecting-ip": ip, ...headers },
            body: body === undefined ? undefined : typeof body === "string" ? body : JSON.stringify(body),
        });
        const response = await handle(request, env, { now: () => clock.t, mailer, fetch });
        const text = await response.text();
        let parsed: unknown = text;

        try {
            parsed = JSON.parse(text);
        } catch {
            // HTML or empty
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
    const admin = { authorization: `Bearer ${ADMIN}` };
    const setIp = (value: string) => { ip = value; };

    return { db, env, clock, mail, call, lastCode, signIn, student, bearer, admin, setIp };
}

export type Setup = ReturnType<typeof setup>;

/** A wrong code that is surely not `code`. */
export const wrong = (code: string) => String((Number(code) + 1) % 1_000_000).padStart(6, "0");
