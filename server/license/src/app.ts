// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// Accounts are optional and only for Netloom Pro and the student licence. An account is an email
// address that proved itself with a 6-digit code. The app keeps an opaque session and a licence
// token signed with Ed25519, which it checks offline.
//
// Plans: "pro" (a lifetime grant: web sale or gift, through the admin endpoint), "student" (one
// year from the student web page, renewable every year up to STUDENT_MAX_YEARS) and "free".
// App Store purchases unlock Pro in the app itself through StoreKit and are not stored here.
// The app's sign-in never grants the student licence; only the web page (/ogrenci) does
// (App Review guideline 3.1.1: no unlocking inside the app outside in-app purchase).

import { isAcademicDomain, parseDomainList } from "./academic.ts";
import { base64UrlEncode, loadSigningKey, randomBytes, randomCode, sha256Hex, signToken, timingSafeEqual,
         toHex } from "./crypto.ts";
import type { SigningKey } from "./crypto.ts";
import { codeMail } from "./mail.ts";
import type { CodePurpose, Mailer } from "./mail.ts";
import { studentPage } from "./student-page.ts";
import type { D1Database, Env } from "./types.ts";

export interface Deps {
    /** seconds since 1970 */
    now(): number;
    mailer: Mailer | null;
}

export const CODE_TTL = 10 * 60;
export const RESEND_AFTER = 60;
export const MAX_ATTEMPTS = 5;
export const TOKEN_TTL = 60 * 86400;          // the app refreshes it when online
export const STUDENT_TERM = 365 * 86400;
export const RENEW_WINDOW = 30 * 86400;       // a student licence can be renewed in its last 30 days
export const MAX_SESSIONS = 10;               // per account; older sessions are dropped

const LIMITS = {
    startIp: { window: 3600, max: 20 },
    startEmail: { window: 3600, max: 6 },
    verifyIp: { window: 3600, max: 60 },
    adminIp: { window: 3600, max: 120 },
};

const SESSION_PATTERN = /^nls_[A-Za-z0-9_-]{43}$/;

class HttpError extends Error {
    status: number;
    code: string;
    extra: Record<string, unknown>;

    constructor(status: number, code: string, extra: Record<string, unknown> = {}) {
        super(code);
        this.status = status;
        this.code = code;
        this.extra = extra;
    }
}

interface Config {
    signer: SigningKey;
    pepper: string;
    adminToken: string | null;
    reviewEmail: string | null;
    reviewCode: string | null;
    studentMaxYears: number;
    academicExtra: string[];
    academicBlocked: string[];
}

interface AccountRow {
    id: string;
    email: string;
    plan: string;
    pro_source: string | null;
    student_until: number | null;
    student_years: number;
    created_at: number;
    updated_at: number;
}

const configCache = new WeakMap<Env, Promise<Config>>();

function loadConfig(env: Env): Promise<Config> {
    let cached = configCache.get(env);

    if (!cached) {
        cached = buildConfig(env);
        configCache.set(env, cached);
        cached.catch(() => configCache.delete(env));
    }

    return cached;
}

async function buildConfig(env: Env): Promise<Config> {
    if (!env.LICENSE_SIGNING_KEY || !env.OTP_PEPPER || env.OTP_PEPPER.length < 16) {
        console.error("licence server: LICENSE_SIGNING_KEY or OTP_PEPPER (16+ characters) is not set");
        throw new HttpError(503, "server_not_configured");
    }

    const years = Number.parseInt(env.STUDENT_MAX_YEARS ?? "", 10);
    const reviewCode = env.REVIEW_CODE?.trim() ?? "";

    return {
        signer: await loadSigningKey(env.LICENSE_SIGNING_KEY),
        pepper: env.OTP_PEPPER,
        adminToken: env.ADMIN_TOKEN && env.ADMIN_TOKEN.length >= 24 ? env.ADMIN_TOKEN : null,
        reviewEmail: normalizeEmail(env.REVIEW_EMAIL),
        reviewCode: /^\d{6}$/.test(reviewCode) ? reviewCode : null,
        studentMaxYears: Number.isFinite(years) && years > 0 ? years : 8,
        academicExtra: parseDomainList(env.ACADEMIC_EXTRA),
        academicBlocked: parseDomainList(env.ACADEMIC_BLOCKED),
    };
}

/** Keyed hash for everything stored about addresses, codes and IPs. */
function keyed(cfg: Config, ...parts: string[]): Promise<string> {
    return sha256Hex([cfg.pepper, ...parts].join("\u0000"));
}

// MARK: - HTTP helpers

const SECURITY_HEADERS = {
    "cache-control": "no-store",
    "x-content-type-options": "nosniff",
    "referrer-policy": "no-referrer",
};

function json(data: unknown, status = 200, headers: Record<string, string> = {}): Response {
    return new Response(JSON.stringify(data), {
        status,
        headers: { "content-type": "application/json; charset=utf-8", ...SECURITY_HEADERS, ...headers },
    });
}

/** JSON bodies only: a cross-site form cannot send them, so no CSRF token is needed. */
async function readJson(request: Request): Promise<Record<string, unknown>> {
    const type = request.headers.get("content-type") ?? "";

    if (!type.toLowerCase().startsWith("application/json")) {
        throw new HttpError(415, "unsupported_media_type");
    }

    if (Number(request.headers.get("content-length") ?? "0") > 4096) {
        throw new HttpError(413, "too_large");
    }

    const text = await request.text();

    if (text.length > 4096) {
        throw new HttpError(413, "too_large");
    }

    try {
        const value: unknown = JSON.parse(text);

        if (value && typeof value === "object" && !Array.isArray(value)) {
            return value as Record<string, unknown>;
        }
    } catch {
        // falls through
    }

    throw new HttpError(400, "bad_request");
}

export function normalizeEmail(value: unknown): string | null {
    if (typeof value !== "string") {
        return null;
    }

    const email = value.trim().toLowerCase();

    if (email.length > 254 || email.includes("..")) {
        return null;
    }

    if (!/^[^\s@<>()",;:\\[\]]{1,64}@([a-z0-9-]+\.)+[a-z0-9-]{2,63}$/.test(email)) {
        return null;
    }

    return email;
}

function normalizeCode(value: unknown): string | null {
    if (typeof value !== "string" && typeof value !== "number") {
        return null;
    }

    const code = String(value).replace(/\s+/g, "");
    return /^\d{6}$/.test(code) ? code : null;
}

function requestLang(request: Request, body: Record<string, unknown>): "tr" | "en" {
    const asked = typeof body.lang === "string" ? body.lang : request.headers.get("accept-language") ?? "";
    return asked.trim().toLowerCase().startsWith("tr") ? "tr" : "en";
}

function clientIp(request: Request): string {
    return request.headers.get("cf-connecting-ip") ?? "unknown";
}

/** Fixed-window counter in D1; throws 429 when the window is full. */
async function limit(db: D1Database, cfg: Config, key: string, rule: { window: number; max: number },
                     now: number): Promise<void> {
    const id = (await keyed(cfg, "rate", key)).slice(0, 40);
    const row = await db.prepare(
        `INSERT INTO rate_limits (id, window_start, count) VALUES (?1, ?2, 1)
         ON CONFLICT(id) DO UPDATE SET
             count = CASE WHEN rate_limits.window_start <= ?3 THEN 1 ELSE rate_limits.count + 1 END,
             window_start = CASE WHEN rate_limits.window_start <= ?3 THEN ?2 ELSE rate_limits.window_start END
         RETURNING count, window_start`,
    ).bind(id, now, now - rule.window).first<{ count: number; window_start: number }>();

    if (row && row.count > rule.max) {
        throw new HttpError(429, "rate_limited", { retry_after: Math.max(1, row.window_start + rule.window - now) });
    }
}

// MARK: - Accounts, plans and tokens

function effectivePlan(account: AccountRow, now: number): { plan: "free" | "student" | "pro"; until: number | null } {
    if (account.plan === "pro") {
        return { plan: "pro", until: null };
    }

    if (account.student_until && account.student_until > now) {
        return { plan: "student", until: account.student_until };
    }

    return { plan: "free", until: null };
}

function publicAccount(account: AccountRow, now: number) {
    const { plan, until } = effectivePlan(account, now);

    return {
        email: account.email,
        plan,
        until,
        student_until: account.student_until,
        student_years: account.student_years,
    };
}

async function issueLicense(cfg: Config, account: AccountRow, now: number): Promise<string> {
    const { plan, until } = effectivePlan(account, now);
    let exp = now + TOKEN_TTL;

    if (plan === "student" && until !== null && until < exp) {
        exp = until;
    }

    return signToken({ iss: "netloom-license", sub: account.id, email: account.email, plan, until, iat: now, exp },
                     cfg.signer);
}

async function upsertAccount(db: D1Database, email: string, now: number): Promise<AccountRow> {
    const row = await db.prepare(
        `INSERT INTO accounts (id, email, plan, student_years, created_at, updated_at)
         VALUES (?1, ?2, 'free', 0, ?3, ?3)
         ON CONFLICT(email) DO UPDATE SET updated_at = excluded.updated_at
         RETURNING *`,
    ).bind(toHex(randomBytes(16)), email, now).first<AccountRow>();

    if (!row) {
        throw new Error("account upsert returned nothing");
    }

    return row;
}

async function findAccount(db: D1Database, email: string): Promise<AccountRow | null> {
    return db.prepare("SELECT * FROM accounts WHERE email = ?1").bind(email).first<AccountRow>();
}

async function createSession(db: D1Database, account: AccountRow, device: string, now: number): Promise<string> {
    const token = "nls_" + base64UrlEncode(randomBytes(32));

    await db.batch([
        db.prepare(`INSERT INTO sessions (token_hash, account_id, device, created_at, last_used_at)
                    VALUES (?1, ?2, ?3, ?4, ?4)`).bind(await sha256Hex(token), account.id, device, now),
        db.prepare(`DELETE FROM sessions WHERE account_id = ?1 AND token_hash NOT IN (
                        SELECT token_hash FROM sessions WHERE account_id = ?1
                        ORDER BY created_at DESC, rowid DESC LIMIT ?2)`).bind(account.id, MAX_SESSIONS),
    ]);

    return token;
}

/** The account behind "Authorization: Bearer nls_..." or 401. */
async function authenticate(request: Request, db: D1Database, now: number): Promise<{ account: AccountRow;
                                                                                        tokenHash: string }> {
    const match = /^Bearer\s+(\S+)$/i.exec(request.headers.get("authorization") ?? "");

    if (!match || !SESSION_PATTERN.test(match[1])) {
        throw new HttpError(401, "unauthorized");
    }

    const tokenHash = await sha256Hex(match[1]);
    const row = await db.prepare(
        `SELECT a.*, s.last_used_at AS session_used FROM sessions s JOIN accounts a ON a.id = s.account_id
         WHERE s.token_hash = ?1`,
    ).bind(tokenHash).first<AccountRow & { session_used: number }>();

    if (!row) {
        throw new HttpError(401, "unauthorized");
    }

    if (now - row.session_used > 3600) {
        await db.prepare("UPDATE sessions SET last_used_at = ?2 WHERE token_hash = ?1").bind(tokenHash, now).run();
    }

    return { account: row, tokenHash };
}

// MARK: - Codes

async function startCode(request: Request, env: Env, deps: Deps, purpose: CodePurpose): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const email = normalizeEmail(body.email);

    if (!email) {
        throw new HttpError(400, "invalid_email");
    }

    if (purpose === "student" && !isAcademicDomain(email.split("@")[1], cfg.academicExtra, cfg.academicBlocked)) {
        throw new HttpError(400, "not_academic");
    }

    const now = deps.now();
    await limit(env.DB, cfg, `start:ip:${clientIp(request)}`, LIMITS.startIp, now);
    await limit(env.DB, cfg, `start:email:${email}`, LIMITS.startEmail, now);

    const id = await keyed(cfg, "code-id", purpose, email);
    const previous = await env.DB.prepare("SELECT sent_at FROM otp_codes WHERE id = ?1").bind(id)
        .first<{ sent_at: number }>();

    if (previous && now - previous.sent_at < RESEND_AFTER) {
        throw new HttpError(429, "cooldown", { retry_after: RESEND_AFTER - (now - previous.sent_at) });
    }

    const review = purpose === "app" && cfg.reviewEmail !== null && cfg.reviewCode !== null
        && email === cfg.reviewEmail;
    const code = review ? cfg.reviewCode! : randomCode();

    if (!review && !deps.mailer) {
        console.error("licence server: no mailer (EMAIL_PROVIDER, MAIL_FROM and its key or binding)");
        throw new HttpError(503, "mail_unavailable");
    }

    await env.DB.prepare(
        `INSERT INTO otp_codes (id, code_hash, expires_at, attempts, sent_at) VALUES (?1, ?2, ?3, 0, ?4)
         ON CONFLICT(id) DO UPDATE SET code_hash = excluded.code_hash, expires_at = excluded.expires_at,
             attempts = 0, sent_at = excluded.sent_at`,
    ).bind(id, await keyed(cfg, "code", id, code), now + CODE_TTL, now).run();

    if (!review) {
        try {
            await deps.mailer!.send({ to: email, ...codeMail(requestLang(request, body), purpose, code) });
        } catch (error) {
            console.error("licence server: sending the code failed", error);
            await env.DB.prepare("DELETE FROM otp_codes WHERE id = ?1").bind(id).run();
            throw new HttpError(502, "mail_failed");
        }
    }

    // the same answer whether or not the address has an account
    return json({ ok: true, expires_in: CODE_TTL, resend_after: RESEND_AFTER });
}

/** Uses up one attempt, then checks the code; a right code works once. */
async function consumeCode(request: Request, env: Env, cfg: Config, now: number, purpose: CodePurpose,
                           email: string, code: string): Promise<void> {
    await limit(env.DB, cfg, `verify:ip:${clientIp(request)}`, LIMITS.verifyIp, now);

    const id = await keyed(cfg, "code-id", purpose, email);
    const row = await env.DB.prepare(
        `UPDATE otp_codes SET attempts = attempts + 1
         WHERE id = ?1 AND attempts < ?2 AND expires_at > ?3
         RETURNING code_hash, attempts`,
    ).bind(id, MAX_ATTEMPTS, now).first<{ code_hash: string; attempts: number }>();

    if (!row) {
        const stale = await env.DB.prepare("SELECT expires_at, attempts FROM otp_codes WHERE id = ?1").bind(id)
            .first<{ expires_at: number; attempts: number }>();

        if (!stale) {
            throw new HttpError(400, "invalid_code");
        }

        await env.DB.prepare("DELETE FROM otp_codes WHERE id = ?1").bind(id).run();

        if (stale.expires_at <= now) {
            throw new HttpError(400, "code_expired");
        }

        throw new HttpError(429, "too_many_attempts");
    }

    if (!timingSafeEqual(await keyed(cfg, "code", id, code), row.code_hash)) {
        if (row.attempts >= MAX_ATTEMPTS) {
            await env.DB.prepare("DELETE FROM otp_codes WHERE id = ?1").bind(id).run();
            throw new HttpError(429, "too_many_attempts");
        }

        throw new HttpError(400, "invalid_code", { attempts_left: MAX_ATTEMPTS - row.attempts });
    }

    const used = await env.DB.prepare("DELETE FROM otp_codes WHERE id = ?1 AND code_hash = ?2")
        .bind(id, row.code_hash).run();

    if (!used.meta?.changes) {
        throw new HttpError(400, "invalid_code");   // another request used it a moment ago
    }
}

function readEmailAndCode(body: Record<string, unknown>): { email: string; code: string } {
    const email = normalizeEmail(body.email);

    if (!email) {
        throw new HttpError(400, "invalid_email");
    }

    const code = normalizeCode(body.code);

    if (!code) {
        throw new HttpError(400, "invalid_code");
    }

    return { email, code };
}

// MARK: - Endpoints

async function verifyApp(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const { email, code } = readEmailAndCode(body);
    const now = deps.now();

    await consumeCode(request, env, cfg, now, "app", email, code);

    const account = await upsertAccount(env.DB, email, now);
    const device = typeof body.device === "string"
        ? body.device.replace(/[\u0000-\u001f\u007f]/g, "").trim().slice(0, 64) : "";
    const session = await createSession(env.DB, account, device, now);

    return json({ session, license: await issueLicense(cfg, account, now), account: publicAccount(account, now) });
}

async function refreshLicense(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const now = deps.now();
    const { account } = await authenticate(request, env.DB, now);

    return json({ license: await issueLicense(cfg, account, now), account: publicAccount(account, now) });
}

async function logout(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { tokenHash } = await authenticate(request, env.DB, deps.now());

    await env.DB.prepare("DELETE FROM sessions WHERE token_hash = ?1").bind(tokenHash).run();
    return json({ ok: true });
}

/** App Review guideline 5.1.1(v): an account made in the app can be deleted from the app. */
async function deleteAccount(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const { account } = await authenticate(request, env.DB, deps.now());

    await env.DB.batch([
        env.DB.prepare("DELETE FROM sessions WHERE account_id = ?1").bind(account.id),
        env.DB.prepare("DELETE FROM otp_codes WHERE id IN (?1, ?2)")
            .bind(await keyed(cfg, "code-id", "app", account.email), await keyed(cfg, "code-id", "student",
                                                                                  account.email)),
        env.DB.prepare("DELETE FROM accounts WHERE id = ?1").bind(account.id),
    ]);

    return json({ ok: true });
}

async function verifyStudent(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const { email, code } = readEmailAndCode(body);

    if (!isAcademicDomain(email.split("@")[1], cfg.academicExtra, cfg.academicBlocked)) {
        throw new HttpError(400, "not_academic");
    }

    const now = deps.now();
    await consumeCode(request, env, cfg, now, "student", email, code);

    const account = await upsertAccount(env.DB, email, now);

    if (account.student_until !== null && account.student_until - now > RENEW_WINDOW) {
        return json({ status: "active", until: account.student_until, years: account.student_years });
    }

    if (account.student_years >= cfg.studentMaxYears) {
        throw new HttpError(403, "student_limit", { years: account.student_years });
    }

    const until = Math.max(now, account.student_until ?? 0) + STUDENT_TERM;

    await env.DB.prepare(
        "UPDATE accounts SET student_until = ?2, student_years = student_years + 1, updated_at = ?3 WHERE id = ?1",
    ).bind(account.id, until, now).run();

    return json({ status: "granted", until, years: account.student_years + 1 });
}

async function requireAdmin(request: Request, env: Env, cfg: Config, now: number): Promise<void> {
    if (!cfg.adminToken) {
        throw new HttpError(404, "not_found");
    }

    await limit(env.DB, cfg, `admin:ip:${clientIp(request)}`, LIMITS.adminIp, now);

    const match = /^Bearer\s+(\S+)$/i.exec(request.headers.get("authorization") ?? "");

    if (!match || !timingSafeEqual(match[1], cfg.adminToken)) {
        throw new HttpError(401, "unauthorized");
    }
}

/** Lifetime Pro for a web sale or a gift (or back to free); can also reset the student years. */
async function adminGrant(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const now = deps.now();

    await requireAdmin(request, env, cfg, now);

    const body = await readJson(request);
    const email = normalizeEmail(body.email);
    const plan = body.plan;

    if (!email || (plan !== "pro" && plan !== "free")) {
        throw new HttpError(400, "bad_request");
    }

    const source = typeof body.source === "string" ? body.source.slice(0, 40) : "admin";
    const account = await upsertAccount(env.DB, email, now);

    await env.DB.prepare(
        `UPDATE accounts SET plan = ?2, pro_source = ?3, updated_at = ?4,
             student_until = CASE WHEN ?5 THEN NULL ELSE student_until END,
             student_years = CASE WHEN ?5 THEN 0 ELSE student_years END
         WHERE id = ?1`,
    ).bind(account.id, plan, plan === "pro" ? source : null, now, body.reset_student === true ? 1 : 0).run();

    const updated = await findAccount(env.DB, email);
    return json({ account: { ...publicAccount(updated!, now), pro_source: updated!.pro_source } });
}

async function adminAccount(request: Request, env: Env, deps: Deps, url: URL): Promise<Response> {
    const cfg = await loadConfig(env);
    const now = deps.now();

    await requireAdmin(request, env, cfg, now);

    const email = normalizeEmail(url.searchParams.get("email"));
    const account = email ? await findAccount(env.DB, email) : null;

    if (!account) {
        throw new HttpError(404, "not_found");
    }

    const sessions = await env.DB.prepare("SELECT COUNT(*) AS n FROM sessions WHERE account_id = ?1")
        .bind(account.id).first<{ n: number }>();

    return json({ account: { ...publicAccount(account, now), pro_source: account.pro_source,
                             created_at: account.created_at }, sessions: sessions?.n ?? 0 });
}

async function publicKeys(env: Env): Promise<Response> {
    const cfg = await loadConfig(env);
    return json({ keys: [{ kid: cfg.signer.kid, alg: "EdDSA", crv: "Ed25519", x: cfg.signer.publicKey }] });
}

export async function handle(request: Request, env: Env, deps: Deps): Promise<Response> {
    const url = new URL(request.url);

    try {
        switch (`${request.method} ${url.pathname}`) {
        case "GET /v1/health":
            return json({ ok: true, service: "netloom-license" });
        case "GET /v1/keys":
            return await publicKeys(env);
        case "POST /v1/auth/start":
            return await startCode(request, env, deps, "app");
        case "POST /v1/auth/verify":
            return await verifyApp(request, env, deps);
        case "POST /v1/license/refresh":
            return await refreshLicense(request, env, deps);
        case "POST /v1/account/logout":
            return await logout(request, env, deps);
        case "POST /v1/account/delete":
            return await deleteAccount(request, env, deps);
        case "POST /v1/student/start":
            return await startCode(request, env, deps, "student");
        case "POST /v1/student/verify":
            return await verifyStudent(request, env, deps);
        case "GET /ogrenci":
        case "GET /student":
            return studentPage(url.pathname === "/student" ? "en" : "tr");
        case "POST /v1/admin/grant":
            return await adminGrant(request, env, deps);
        case "GET /v1/admin/account":
            return await adminAccount(request, env, deps, url);
        }

        return json({ error: "not_found" }, 404);
    } catch (error) {
        if (error instanceof HttpError) {
            const headers: Record<string, string> = {};

            if (typeof error.extra.retry_after === "number") {
                headers["retry-after"] = String(error.extra.retry_after);
            }

            return json({ error: error.code, ...error.extra }, error.status, headers);
        }

        console.error("licence server error", error);
        return json({ error: "server_error" }, 500);
    }
}

/** Daily: drops expired codes, old rate-limit windows and sessions unused for over a year. */
export async function cleanup(db: D1Database, now: number): Promise<void> {
    await db.batch([
        db.prepare("DELETE FROM otp_codes WHERE expires_at <= ?1").bind(now),
        db.prepare("DELETE FROM rate_limits WHERE window_start <= ?1").bind(now - 86400),
        db.prepare("DELETE FROM sessions WHERE last_used_at <= ?1").bind(now - 400 * 86400),
    ]);
}
