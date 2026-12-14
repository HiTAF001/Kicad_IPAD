// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Accounts are optional and only for Netloom Pro, the student licence and master keys. An account
// is an email address that proved itself: with a 6-digit code, or by signing in with Apple, Google
// or GitHub (accounts are linked by verified address). The app keeps an opaque session and a
// licence token signed with Ed25519, which it checks offline.
//
// Plans, strongest first: "master" (a master key linked to the address on the web page: every
// feature, no end), "pro" (a lifetime grant: web sale or gift, through the admin endpoint),
// "student" (one year from the student web page, renewable every year up to STUDENT_MAX_YEARS)
// and "free". App Store purchases unlock Pro in the app itself through StoreKit and are not stored
// here. The app never grants the student licence or redeems a key; only the web pages do
// (App Review guideline 3.1.1: no unlocking inside the app outside in-app purchase).
//
// The same Worker serves the website (src/site.ts): an account page with the app's sign-in and
// sessions, and Pro sold through a payment provider (src/checkout.ts) whose webhook grants it.

import { isAcademicDomain, parseDomainList } from "./academic.ts";
import { DEV_SIGNATURE_HEADER, checkoutFromEnv, signDevWebhook } from "./checkout.ts";
import type { CheckoutEvent, CheckoutProvider } from "./checkout.ts";
import { base64UrlEncode, loadSigningKey, openText, randomBytes, randomCode, sealText, sha256Base64Url, sha256Hex,
         signToken, timingSafeEqual, toHex } from "./crypto.ts";
import type { SigningKey } from "./crypto.ts";
import type { Fetch } from "./jwt.ts";
import { LINKS } from "./layout.ts";
import { codeMail } from "./mail.ts";
import type { CodePurpose, Mailer } from "./mail.ts";
import { HASH_PATTERN, LABEL_PATTERN, hashMasterKey, normalizeMasterKey } from "./master.ts";
import { ProviderError, appleIdentity, appleRefreshToken, appleRevoke, authorizeUrl, providersFromEnv,
         webIdentity } from "./oauth.ts";
import type { Identity, Provider, Providers, WebProvider } from "./oauth.ts";
import { PAGE_PATHS, expiredPage, webPage } from "./pages.ts";
import type { PagePath } from "./pages.ts";
import { SITE_PATHS, devCheckoutPage, sitePage } from "./site.ts";
import type { D1Database, Env } from "./types.ts";

export interface Deps {
    /** seconds since 1970 */
    now(): number;
    mailer: Mailer | null;
    /** outgoing HTTP to the sign-in providers; the global fetch when left out */
    fetch?: Fetch;
}

export const CODE_TTL = 10 * 60;
export const RESEND_AFTER = 60;
export const MAX_ATTEMPTS = 5;
export const TOKEN_TTL = 60 * 86400;          // the app refreshes it when online
export const STUDENT_TERM = 365 * 86400;
export const RENEW_WINDOW = 30 * 86400;       // a student licence can be renewed in its last 30 days
export const MAX_SESSIONS = 10;               // per account; older sessions are dropped
export const STATE_TTL = 10 * 60;             // a sign-in at Google or GitHub in progress
export const TICKET_TTL = 5 * 60;             // its result, waiting to be picked up
export const MAX_ADMIN_KEYS = 30;             // master keys per admin request

const LIMITS = {
    startIp: { window: 3600, max: 20 },
    startEmail: { window: 3600, max: 6 },
    verifyIp: { window: 3600, max: 60 },
    oauthIp: { window: 3600, max: 30 },
    adminIp: { window: 3600, max: 120 },
    checkout: { window: 3600, max: 10 },
};

const SESSION_PATTERN = /^nls_[A-Za-z0-9_-]{43}$/;
const TICKET_PATTERN = /^nlt_[A-Za-z0-9_-]{43}$/;
const CHALLENGE_PATTERN = /^[A-Za-z0-9_-]{43}$/;
const VERIFIER_PATTERN = /^[A-Za-z0-9_-]{43,128}$/;
const SESSION_ID_PATTERN = /^[0-9a-f]{24}$/;
const MAX_WEBHOOK = 65536;
const SEP = String.fromCharCode(0);

/** Where a web sign-in goes back to: the app (netloom://auth), a licence page or the account page. */
type ReturnTo = "app" | PagePath | "hesap" | "account";
const STUDENT_PAGES: readonly ReturnTo[] = ["ogrenci", "student"];
const MASTER_PAGES: readonly ReturnTo[] = ["anahtar", "key"];
/** a session for the app or for the account page */
const SESSION_PLACES: readonly ReturnTo[] = ["app", "hesap", "account"];

function isReturn(value: string): value is ReturnTo {
    return value === "app" || value === "hesap" || value === "account" || Object.hasOwn(PAGE_PATHS, value);
}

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
    providers: Providers;
    publicUrl: string | null;
    /** web sales; null = closed */
    checkout: CheckoutProvider | null;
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

interface MasterKeyRow {
    label: string;
    key_hash: string;
    bound_email: string | null;
    bound_at: number | null;
    revoked_at: number | null;
    created_at: number;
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

/** PUBLIC_URL as an origin: https, or http on localhost for development. */
function parsePublicUrl(value: string | undefined): string | null {
    const text = value?.trim();

    if (!text) {
        return null;
    }

    try {
        const url = new URL(text);
        const local = url.hostname === "localhost" || url.hostname === "127.0.0.1";

        if (url.protocol === "https:" || (url.protocol === "http:" && local)) {
            return url.origin;
        }
    } catch {
        // falls through
    }

    console.error("licence server: PUBLIC_URL is not an https origin; using the request's origin");
    return null;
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
        providers: providersFromEnv(env),
        publicUrl: parsePublicUrl(env.PUBLIC_URL),
        checkout: checkoutFromEnv(env),
    };
}

/** Keyed hash for everything stored about addresses, codes, states, tickets and IPs. */
function keyed(cfg: Config, ...parts: string[]): Promise<string> {
    return sha256Hex([cfg.pepper, ...parts].join(SEP));
}

function fetcher(deps: Deps): Fetch {
    return deps.fetch ?? ((input, init) => fetch(input, init));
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

function redirect(location: string): Response {
    return new Response(null, { status: 302, headers: { location, ...SECURITY_HEADERS } });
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

/** The device name the app sends, without control characters. */
function cleanDevice(value: unknown): string {
    if (typeof value !== "string") {
        return "";
    }

    return [...value].filter((ch) => ch.charCodeAt(0) >= 32 && ch.charCodeAt(0) !== 127).join("").trim()
        .slice(0, 64);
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

function isAcademic(cfg: Config, email: string): boolean {
    return isAcademicDomain(email.split("@")[1], cfg.academicExtra, cfg.academicBlocked);
}

// MARK: - Accounts, plans and tokens

type Plan = "free" | "student" | "pro" | "master";

async function hasMasterKey(db: D1Database, email: string): Promise<boolean> {
    const row = await db.prepare(
        "SELECT 1 AS hit FROM master_keys WHERE bound_email = ?1 AND revoked_at IS NULL LIMIT 1",
    ).bind(email).first();

    return row !== null;
}

async function planOf(db: D1Database, account: AccountRow, now: number): Promise<{ plan: Plan;
                                                                                   until: number | null }> {
    if (await hasMasterKey(db, account.email)) {
        return { plan: "master", until: null };
    }

    if (account.plan === "pro") {
        return { plan: "pro", until: null };
    }

    if (account.student_until && account.student_until > now) {
        return { plan: "student", until: account.student_until };
    }

    return { plan: "free", until: null };
}

/** The signed licence token and what the app shows about the account. */
async function licenseAnswer(cfg: Config, db: D1Database, account: AccountRow, now: number) {
    const { plan, until } = await planOf(db, account, now);
    let exp = now + TOKEN_TTL;

    if (plan === "student" && until !== null && until < exp) {
        exp = until;
    }

    const license = await signToken({ iss: "netloom-license", sub: account.id, email: account.email, plan, until,
                                      iat: now, exp }, cfg.signer);

    return {
        license,
        account: { email: account.email, plan, until, student_until: account.student_until,
                   student_years: account.student_years },
    };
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
        db.prepare(`INSERT INTO sessions (token_hash, account_id, device, created_at, last_used_at, id)
                    VALUES (?1, ?2, ?3, ?4, ?4, ?5)`).bind(await sha256Hex(token), account.id, device, now,
                                                           toHex(randomBytes(12))),
        db.prepare(`DELETE FROM sessions WHERE account_id = ?1 AND token_hash NOT IN (
                        SELECT token_hash FROM sessions WHERE account_id = ?1
                        ORDER BY created_at DESC, rowid DESC LIMIT ?2)`).bind(account.id, MAX_SESSIONS),
    ]);

    return token;
}

/** A new app session: what every way of signing in to the app answers. */
async function sessionAnswer(cfg: Config, db: D1Database, account: AccountRow, device: unknown, now: number) {
    const session = await createSession(db, account, cleanDevice(device), now);
    return { session, ...await licenseAnswer(cfg, db, account, now) };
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

/**
 * The account of a provider identity: the one it signed in to before, else the account with its
 * verified address (made if needed), which it is then linked to.
 */
async function accountForIdentity(db: D1Database, provider: Provider, identity: Identity, now: number,
                                  appleRefresh: string | null): Promise<AccountRow> {
    const known = await db.prepare(
        `SELECT a.* FROM identities i JOIN accounts a ON a.id = i.account_id
         WHERE i.provider = ?1 AND i.subject = ?2`,
    ).bind(provider, identity.subject).first<AccountRow>();

    if (known) {
        if (appleRefresh) {
            await db.prepare("UPDATE identities SET apple_refresh = ?3 WHERE provider = ?1 AND subject = ?2")
                .bind(provider, identity.subject, appleRefresh).run();
        }

        return known;
    }

    const email = normalizeEmail(identity.email);

    if (!email) {
        throw new HttpError(400, "email_required");
    }

    const account = await upsertAccount(db, email, now);

    await db.prepare(
        `INSERT INTO identities (provider, subject, account_id, email, apple_refresh, created_at)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6)
         ON CONFLICT(provider, subject) DO UPDATE SET account_id = excluded.account_id, email = excluded.email,
             apple_refresh = COALESCE(excluded.apple_refresh, identities.apple_refresh)`,
    ).bind(provider, identity.subject, account.id, email, appleRefresh, now).run();

    return account;
}

// MARK: - Master keys

/** SHA-256 of the normalised key, or 400 invalid_key. */
async function readMasterKey(value: unknown): Promise<string> {
    const normalized = normalizeMasterKey(value);

    if (!normalized) {
        throw new HttpError(400, "invalid_key");
    }

    return hashMasterKey(normalized);
}

/** The key's row; 400 invalid_key when it is unknown, 403 key_revoked when it was revoked. */
async function findMasterKey(db: D1Database, keyHash: string): Promise<MasterKeyRow> {
    const row = await db.prepare("SELECT * FROM master_keys WHERE key_hash = ?1").bind(keyHash)
        .first<MasterKeyRow>();

    if (!row) {
        throw new HttpError(400, "invalid_key");
    }

    if (row.revoked_at !== null) {
        throw new HttpError(403, "key_revoked");
    }

    return row;
}

/** A key belongs to the first address it is linked to. */
function checkMasterEmail(row: MasterKeyRow, email: string): void {
    if (row.bound_email !== null && row.bound_email !== email) {
        throw new HttpError(409, "key_used");
    }
}

async function bindMasterKey(db: D1Database, row: MasterKeyRow, email: string,
                             now: number): Promise<"bound" | "already"> {
    checkMasterEmail(row, email);

    if (row.bound_email === email) {
        return "already";
    }

    const updated = await db.prepare(
        `UPDATE master_keys SET bound_email = ?2, bound_at = ?3
         WHERE key_hash = ?1 AND revoked_at IS NULL AND bound_email IS NULL RETURNING label`,
    ).bind(row.key_hash, email, now).first();

    if (!updated) {
        // revoked or linked by someone else a moment ago
        const fresh = await findMasterKey(db, row.key_hash);
        checkMasterEmail(fresh, email);
        return "already";
    }

    return "bound";
}

function publicMasterKey(row: MasterKeyRow) {
    return { label: row.label, bound_email: row.bound_email, bound_at: row.bound_at, revoked_at: row.revoked_at,
             created_at: row.created_at };
}

// MARK: - Codes

/** A code's id covers what it is for and, for a master key, which key. */
function codeScope(purpose: CodePurpose, keyHash = ""): string {
    return purpose === "master" ? `master:${keyHash}` : purpose;
}

interface CodeRequest {
    purpose: CodePurpose;
    email: string;
    scope?: string;
    /** checks to run after the rate limits, before anything is sent */
    precheck?: () => Promise<void>;
}

async function sendCode(request: Request, env: Env, deps: Deps, cfg: Config, body: Record<string, unknown>,
                        what: CodeRequest): Promise<Response> {
    const { purpose, email } = what;
    const now = deps.now();

    await limit(env.DB, cfg, `start:ip:${clientIp(request)}`, LIMITS.startIp, now);
    await limit(env.DB, cfg, `start:email:${email}`, LIMITS.startEmail, now);
    await what.precheck?.();

    const id = await keyed(cfg, "code-id", what.scope ?? purpose, email);
    const previous = await env.DB.prepare("SELECT sent_at FROM otp_codes WHERE id = ?1").bind(id)
        .first<{ sent_at: number }>();

    if (previous && now - previous.sent_at < RESEND_AFTER) {
        throw new HttpError(429, "cooldown", { retry_after: RESEND_AFTER - (now - previous.sent_at) });
    }

    const review = purpose === "app" && cfg.reviewEmail !== null && cfg.reviewCode !== null
        && email === cfg.reviewEmail;
    const code = review ? cfg.reviewCode! : randomCode();

    if (!review && !deps.mailer) {
        console.error("licence server: no mailer (EMAIL_PROVIDER and its settings)");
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
async function consumeCode(request: Request, env: Env, cfg: Config, now: number, scope: string, email: string,
                           code: string): Promise<void> {
    await limit(env.DB, cfg, `verify:ip:${clientIp(request)}`, LIMITS.verifyIp, now);

    const id = await keyed(cfg, "code-id", scope, email);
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

function readEmail(body: Record<string, unknown>): string {
    const email = normalizeEmail(body.email);

    if (!email) {
        throw new HttpError(400, "invalid_email");
    }

    return email;
}

function readEmailAndCode(body: Record<string, unknown>): { email: string; code: string } {
    const email = readEmail(body);
    const code = normalizeCode(body.code);

    if (!code) {
        throw new HttpError(400, "invalid_code");
    }

    return { email, code };
}

// MARK: - Sign-in at Google and GitHub (web flow)

function origin(cfg: Config, url: URL): string {
    return cfg.publicUrl ?? url.origin;
}

function callbackUri(cfg: Config, url: URL, provider: WebProvider): string {
    return `${origin(cfg, url)}/v1/oauth/${provider}/callback`;
}

/** Back to the app (netloom://auth?...) or to the web page (/<page>#...). */
function backTo(cfg: Config, url: URL, returnTo: ReturnTo, params: Record<string, string>): Response {
    const query = new URLSearchParams(params).toString();
    return redirect(returnTo === "app" ? `netloom://auth?${query}` : `${origin(cfg, url)}/${returnTo}#${query}`);
}

/**
 * GET /v1/oauth/<provider>/start?challenge=...&return=...: the client keeps a random verifier and
 * sends its base64url SHA-256; only a client that has the verifier can use the result.
 */
async function oauthStart(request: Request, env: Env, deps: Deps, url: URL, provider: WebProvider): Promise<Response> {
    const cfg = await loadConfig(env);
    const returnTo = url.searchParams.get("return") ?? "";
    const challenge = url.searchParams.get("challenge") ?? "";

    if (!isReturn(returnTo) || !CHALLENGE_PATTERN.test(challenge)) {
        throw new HttpError(400, "bad_request");
    }

    const client = cfg.providers[provider];

    if (!client) {
        return backTo(cfg, url, returnTo, { error: "provider_disabled" });
    }

    const now = deps.now();

    try {
        await limit(env.DB, cfg, `oauth:ip:${clientIp(request)}`, LIMITS.oauthIp, now);
    } catch (error) {
        if (error instanceof HttpError) {
            return backTo(cfg, url, returnTo, { error: error.code });
        }

        throw error;
    }

    const state = base64UrlEncode(randomBytes(32));

    await env.DB.prepare(
        `INSERT INTO oauth_states (state_hash, provider, challenge, return_to, expires_at)
         VALUES (?1, ?2, ?3, ?4, ?5)`,
    ).bind(await keyed(cfg, "state", state), provider, challenge, returnTo, now + STATE_TTL).run();

    return redirect(authorizeUrl(provider, client, callbackUri(cfg, url, provider), state));
}

/** GET /v1/oauth/<provider>/callback: the provider's answer becomes a one-time ticket. */
async function oauthCallback(env: Env, deps: Deps, url: URL, provider: WebProvider): Promise<Response> {
    const cfg = await loadConfig(env);
    const state = url.searchParams.get("state") ?? "";
    const now = deps.now();

    if (!state || state.length > 128) {
        return expiredPage();
    }

    const row = await env.DB.prepare(
        "DELETE FROM oauth_states WHERE state_hash = ?1 RETURNING provider, challenge, return_to, expires_at",
    ).bind(await keyed(cfg, "state", state)).first<{ provider: string; challenge: string; return_to: string;
                                                     expires_at: number }>();

    if (!row || row.provider !== provider || row.expires_at <= now || !isReturn(row.return_to)) {
        return expiredPage();
    }

    const returnTo = row.return_to;
    const client = cfg.providers[provider];
    const code = url.searchParams.get("code");

    if (!client) {
        return backTo(cfg, url, returnTo, { error: "provider_disabled" });
    }

    if (!code) {
        return backTo(cfg, url, returnTo, { error: "cancelled" });   // e.g. access_denied
    }

    let identity: Identity;

    try {
        identity = await webIdentity(provider, client, code, callbackUri(cfg, url, provider), fetcher(deps), now);
    } catch (error) {
        const reason = error instanceof ProviderError ? error.code : "provider_failed";

        if (reason === "provider_failed") {
            console.error(`licence server: sign-in with ${provider} failed`, error);
        }

        return backTo(cfg, url, returnTo, { error: reason });
    }

    const email = normalizeEmail(identity.email);

    if (!email) {
        return backTo(cfg, url, returnTo, { error: "email_unverified" });
    }

    const ticket = "nlt_" + base64UrlEncode(randomBytes(32));

    await env.DB.prepare(
        `INSERT INTO login_tickets (ticket_hash, provider, subject, email, challenge, return_to, expires_at)
         VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)`,
    ).bind(await keyed(cfg, "ticket", ticket), provider, identity.subject, email, row.challenge, returnTo,
           now + TICKET_TTL).run();

    return backTo(cfg, url, returnTo, { ticket });
}

/** Redeems a ticket once, with the verifier behind its challenge, for one of the `allowed` places. */
async function consumeTicket(request: Request, env: Env, cfg: Config, now: number, body: Record<string, unknown>,
                             allowed: readonly ReturnTo[]): Promise<{ provider: WebProvider; subject: string;
                                                                      email: string }> {
    await limit(env.DB, cfg, `verify:ip:${clientIp(request)}`, LIMITS.verifyIp, now);

    const { ticket, verifier } = body;

    if (typeof ticket !== "string" || !TICKET_PATTERN.test(ticket) || typeof verifier !== "string"
        || !VERIFIER_PATTERN.test(verifier)) {
        throw new HttpError(400, "invalid_ticket");
    }

    const row = await env.DB.prepare(
        `DELETE FROM login_tickets WHERE ticket_hash = ?1
         RETURNING provider, subject, email, challenge, return_to, expires_at`,
    ).bind(await keyed(cfg, "ticket", ticket)).first<{ provider: WebProvider; subject: string; email: string;
                                                       challenge: string; return_to: ReturnTo;
                                                       expires_at: number }>();

    if (!row || row.expires_at <= now || !allowed.includes(row.return_to)
        || !timingSafeEqual(await sha256Base64Url(verifier), row.challenge)) {
        throw new HttpError(400, "invalid_ticket");
    }

    return { provider: row.provider, subject: row.subject, email: row.email };
}

// MARK: - App endpoints

async function startApp(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    return sendCode(request, env, deps, cfg, body, { purpose: "app", email: readEmail(body) });
}

async function verifyApp(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const { email, code } = readEmailAndCode(body);
    const now = deps.now();

    await consumeCode(request, env, cfg, now, codeScope("app"), email, code);

    const account = await upsertAccount(env.DB, email, now);
    return json(await sessionAnswer(cfg, env.DB, account, body.device, now));
}

/** POST /v1/auth/ticket: the app or the account page finishes a Google or GitHub sign-in. */
async function ticketApp(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const now = deps.now();
    const ticket = await consumeTicket(request, env, cfg, now, body, SESSION_PLACES);
    const account = await accountForIdentity(env.DB, ticket.provider, { subject: ticket.subject,
                                                                        email: ticket.email }, now, null);

    return json(await sessionAnswer(cfg, env.DB, account, body.device, now));
}

/**
 * POST /v1/auth/apple: Sign in with Apple from the app. `nonce` is the app's random nonce; the
 * request to Apple carried its SHA-256 (hex). The authorization code is traded for a refresh
 * token, kept encrypted only to revoke it when the account is deleted.
 */
async function signInApple(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const client = cfg.providers.apple;

    if (!client) {
        throw new HttpError(404, "provider_disabled");
    }

    const body = await readJson(request);
    const now = deps.now();

    await limit(env.DB, cfg, `verify:ip:${clientIp(request)}`, LIMITS.verifyIp, now);

    const { identity_token: token, nonce, authorization_code: code } = body;

    if (typeof token !== "string" || typeof nonce !== "string" || nonce.length < 16 || nonce.length > 128) {
        throw new HttpError(400, "invalid_token");
    }

    let identity: Identity;

    try {
        identity = await appleIdentity(client, token, await sha256Hex(nonce), fetcher(deps), now);
    } catch (error) {
        if (error instanceof ProviderError) {
            throw new HttpError(401, error.code);
        }

        console.error("licence server: checking the Apple identity token failed", error);
        throw new HttpError(502, "provider_failed");
    }

    let refresh: string | null = null;

    if (typeof code === "string" && code.length > 0 && code.length <= 1024) {
        try {
            const token = await appleRefreshToken(client, code, fetcher(deps), now);
            refresh = token ? await sealText(cfg.pepper, "apple-refresh", token) : null;
        } catch (error) {
            console.error("licence server: Apple token exchange failed", error);
        }
    }

    const account = await accountForIdentity(env.DB, "apple", identity, now, refresh);
    return json(await sessionAnswer(cfg, env.DB, account, body.device, now));
}

async function refreshLicense(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const now = deps.now();
    const { account } = await authenticate(request, env.DB, now);

    return json(await licenseAnswer(cfg, env.DB, account, now));
}

async function logout(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { tokenHash } = await authenticate(request, env.DB, deps.now());

    await env.DB.prepare("DELETE FROM sessions WHERE token_hash = ?1").bind(tokenHash).run();
    return json({ ok: true });
}

/**
 * App Review guideline 5.1.1(v): an account made in the app can be deleted from the app. Sign in
 * with Apple is revoked at Apple too, and master keys are freed (except the App Review account's).
 */
async function deleteAccount(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const now = deps.now();
    const { account } = await authenticate(request, env.DB, now);
    const apple = await env.DB.prepare(
        "SELECT apple_refresh FROM identities WHERE account_id = ?1 AND provider = 'apple' AND apple_refresh IS NOT NULL",
    ).bind(account.id).all<{ apple_refresh: string }>();

    for (const row of apple.results) {
        const token = await openText(cfg.pepper, "apple-refresh", row.apple_refresh);

        if (!token || !cfg.providers.apple) {
            console.error("licence server: an Apple refresh token could not be revoked (no key or settings)");
            continue;
        }

        try {
            await appleRevoke(cfg.providers.apple, token, fetcher(deps), now);
        } catch (error) {
            console.error("licence server: revoking at Apple failed", error);
        }
    }

    const statements = [
        env.DB.prepare("DELETE FROM sessions WHERE account_id = ?1").bind(account.id),
        env.DB.prepare("DELETE FROM otp_codes WHERE id IN (?1, ?2)")
            .bind(await keyed(cfg, "code-id", codeScope("app"), account.email),
                  await keyed(cfg, "code-id", codeScope("student"), account.email)),
        env.DB.prepare("DELETE FROM login_tickets WHERE email = ?1").bind(account.email),
        env.DB.prepare("DELETE FROM identities WHERE account_id = ?1").bind(account.id),
        env.DB.prepare("UPDATE orders SET account_id = NULL WHERE account_id = ?1").bind(account.id),
        env.DB.prepare("DELETE FROM accounts WHERE id = ?1").bind(account.id),
    ];

    if (account.email !== cfg.reviewEmail) {
        statements.push(env.DB.prepare("UPDATE master_keys SET bound_email = NULL, bound_at = NULL WHERE bound_email = ?1")
            .bind(account.email));
    }

    await env.DB.batch(statements);
    return json({ ok: true });
}

/** GET /v1/providers: the ways of signing in that are switched on, for the app's buttons. */
async function providerList(env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);

    return json({ email: deps.mailer !== null, apple: cfg.providers.apple !== null,
                  google: cfg.providers.google !== null, github: cfg.providers.github !== null });
}

// MARK: - Website: the account page and web sales

/** GET /v1/account: the account page's view - plan, signed-in devices, sign-in services, web orders. */
async function accountInfo(request: Request, env: Env, deps: Deps): Promise<Response> {
    const now = deps.now();
    const { account, tokenHash } = await authenticate(request, env.DB, now);
    const { plan, until } = await planOf(env.DB, account, now);
    const sessions = await env.DB.prepare(
        `SELECT id, device, created_at, last_used_at, token_hash = ?2 AS current FROM sessions
         WHERE account_id = ?1 ORDER BY current DESC, last_used_at DESC`,
    ).bind(account.id, tokenHash).all<{ id: string; device: string; created_at: number; last_used_at: number;
                                        current: number }>();
    const identities = await env.DB.prepare("SELECT provider FROM identities WHERE account_id = ?1 ORDER BY provider")
        .bind(account.id).all<{ provider: string }>();
    const orders = await env.DB.prepare(
        "SELECT id, status, created_at FROM orders WHERE account_id = ?1 ORDER BY created_at",
    ).bind(account.id).all<{ id: string; status: string; created_at: number }>();

    return json({
        account: { email: account.email, plan, until, student_until: account.student_until,
                   student_years: account.student_years, pro_source: account.pro_source,
                   created_at: account.created_at },
        sessions: sessions.results.map((s) => ({ id: s.id, device: s.device, created_at: s.created_at,
                                                 last_used_at: s.last_used_at, current: s.current === 1 })),
        providers: identities.results.map((r) => r.provider),
        // the provider's order number, which the buyer quotes to support
        orders: orders.results.map((o) => ({ id: o.id.slice(o.id.indexOf(":") + 1), status: o.status,
                                             created_at: o.created_at })),
    });
}

/** POST /v1/account/sessions/revoke {id}: signs one device of the account out. */
async function revokeSession(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { account } = await authenticate(request, env.DB, deps.now());
    const body = await readJson(request);

    if (typeof body.id !== "string" || !SESSION_ID_PATTERN.test(body.id)) {
        throw new HttpError(400, "bad_request");
    }

    const result = await env.DB.prepare("DELETE FROM sessions WHERE id = ?1 AND account_id = ?2")
        .bind(body.id, account.id).run();

    if (!result.meta?.changes) {
        throw new HttpError(404, "not_found");
    }

    return json({ ok: true });
}

/** POST /v1/checkout: the payment provider's checkout for the signed-in account. */
async function startCheckout(request: Request, env: Env, deps: Deps, url: URL): Promise<Response> {
    const cfg = await loadConfig(env);
    const checkout = cfg.checkout;

    if (!checkout) {
        throw new HttpError(404, "sales_closed");
    }

    const now = deps.now();
    const { account } = await authenticate(request, env.DB, now);
    const body = await readJson(request);

    await limit(env.DB, cfg, `checkout:${account.id}`, LIMITS.checkout, now);

    const { plan } = await planOf(env.DB, account, now);

    if (plan === "pro" || plan === "master") {
        throw new HttpError(409, "already_pro");
    }

    const lang = requestLang(request, body);
    const page = `${origin(cfg, url)}/${LINKS.account[lang]}`;

    try {
        const { url: target } = await checkout.createCheckout({
            accountId: account.id, email: account.email, lang,
            successUrl: `${page}?purchase=done`, cancelUrl: `${page}?purchase=cancelled`,
        }, fetcher(deps));

        return json({ url: target });
    } catch (error) {
        console.error("licence server: creating the checkout failed", error);
        throw new HttpError(502, "checkout_failed");
    }
}

/**
 * One paid or refunded order. Idempotent, so webhooks can come twice or out of order: an order is
 * granted once, a refund that arrives first keeps the payment from granting, and a refund takes
 * Pro away only when it came from web orders and no other paid order is left.
 */
async function fulfil(db: D1Database, provider: string, event: CheckoutEvent, now: number): Promise<void> {
    const orderId = `${provider}:${event.orderId}`;

    if (event.kind === "refunded") {
        await db.batch([
            db.prepare(
                `INSERT INTO orders (id, account_id, status, created_at, updated_at) VALUES (?1, ?2, 'refunded', ?3, ?3)
                 ON CONFLICT(id) DO UPDATE SET status = 'refunded', updated_at = excluded.updated_at`,
            ).bind(orderId, event.accountId, now),
            db.prepare(
                `UPDATE accounts SET plan = 'free', pro_source = NULL, updated_at = ?2
                 WHERE id = (SELECT account_id FROM orders WHERE id = ?1) AND plan = 'pro' AND pro_source = 'web'
                   AND NOT EXISTS (SELECT 1 FROM orders WHERE account_id = accounts.id AND status = 'paid')`,
            ).bind(orderId, now),
        ]);
        return;
    }

    if (await db.prepare("SELECT 1 AS hit FROM orders WHERE id = ?1").bind(orderId).first()) {
        return;   // granted before, or refunded before it was paid
    }

    // the account the checkout was made for, else the buyer's address
    let account = event.accountId
        ? await db.prepare("SELECT * FROM accounts WHERE id = ?1").bind(event.accountId).first<AccountRow>() : null;

    if (!account) {
        const email = normalizeEmail(event.email);

        if (!email) {
            console.error(`licence server: order ${orderId} has no account and no address; grant Pro by hand`);
            await db.prepare(
                `INSERT INTO orders (id, account_id, status, created_at, updated_at) VALUES (?1, NULL, 'paid', ?2, ?2)
                 ON CONFLICT(id) DO NOTHING`,
            ).bind(orderId, now).run();
            return;
        }

        account = await upsertAccount(db, email, now);
    }

    await db.batch([
        db.prepare(
            `INSERT INTO orders (id, account_id, status, created_at, updated_at) VALUES (?1, ?2, 'paid', ?3, ?3)
             ON CONFLICT(id) DO NOTHING`,
        ).bind(orderId, account.id, now),
        db.prepare(
            `UPDATE accounts SET plan = 'pro', updated_at = ?2,
                 pro_source = CASE WHEN plan = 'pro' AND pro_source IS NOT NULL THEN pro_source ELSE 'web' END
             WHERE id = ?1 AND EXISTS (SELECT 1 FROM orders WHERE id = ?3 AND account_id = ?1 AND status = 'paid')`,
        ).bind(account.id, now, orderId),
    ]);
}

/** POST /v1/checkout/webhook: the payment provider reports paid and refunded orders. */
async function checkoutWebhook(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const checkout = cfg.checkout;

    if (!checkout) {
        throw new HttpError(404, "not_found");
    }

    if (Number(request.headers.get("content-length") ?? "0") > MAX_WEBHOOK) {
        throw new HttpError(413, "too_large");
    }

    const body = await request.text();

    if (body.length > MAX_WEBHOOK) {
        throw new HttpError(413, "too_large");
    }

    const now = deps.now();
    const events = await checkout.readWebhook(request.headers, body, now);

    if (events === null) {
        throw new HttpError(401, "bad_signature");
    }

    for (const event of events) {
        await fulfil(env.DB, checkout.name, event, now);
    }

    return json({ ok: true });
}

/** POST /v1/checkout/dev/pay: the dev checkout's "pay" sends itself a signed webhook (DEV_MODE only). */
async function devPay(request: Request, env: Env, deps: Deps, url: URL): Promise<Response> {
    const now = deps.now();
    const { account } = await authenticate(request, env.DB, now);
    const body = JSON.stringify({ type: "order.paid", order: { id: "ord_" + toHex(randomBytes(8)),
                                                               account_id: account.id, email: account.email } });
    const signature = await signDevWebhook(env.CHECKOUT_WEBHOOK_SECRET!.trim(), body, now);
    const webhook = new Request(new URL("/v1/checkout/webhook", url), {
        method: "POST", headers: { "content-type": "application/json", [DEV_SIGNATURE_HEADER]: signature }, body,
    });

    return handle(webhook, env, deps);
}

async function site(request: Request, env: Env, path: string): Promise<Response> {
    const cfg = await loadConfig(env);

    return sitePage(path, request.headers.get("accept-language") ?? "", {
        google: cfg.providers.google !== null,
        github: cfg.providers.github !== null,
        merchant: cfg.checkout?.merchant ?? null,
    });
}

// MARK: - Web page endpoints (student licence, master keys)

async function startStudent(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const email = readEmail(body);

    if (!isAcademic(cfg, email)) {
        throw new HttpError(400, "not_academic");
    }

    return sendCode(request, env, deps, cfg, body, { purpose: "student", email });
}

/** A year of the student licence, unless the current one has more than RENEW_WINDOW left. */
async function grantStudent(cfg: Config, db: D1Database, email: string, now: number) {
    const account = await upsertAccount(db, email, now);

    if (account.student_until !== null && account.student_until - now > RENEW_WINDOW) {
        return { status: "active", email, until: account.student_until, years: account.student_years };
    }

    if (account.student_years >= cfg.studentMaxYears) {
        throw new HttpError(403, "student_limit", { years: account.student_years });
    }

    const until = Math.max(now, account.student_until ?? 0) + STUDENT_TERM;

    await db.prepare(
        "UPDATE accounts SET student_until = ?2, student_years = student_years + 1, updated_at = ?3 WHERE id = ?1",
    ).bind(account.id, until, now).run();

    return { status: "granted", email, until, years: account.student_years + 1 };
}

async function verifyStudent(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const { email, code } = readEmailAndCode(body);

    if (!isAcademic(cfg, email)) {
        throw new HttpError(400, "not_academic");
    }

    const now = deps.now();
    await consumeCode(request, env, cfg, now, codeScope("student"), email, code);
    return json(await grantStudent(cfg, env.DB, email, now));
}

/** POST /v1/student/ticket: the student page after Google or GitHub (its verified address counts). */
async function ticketStudent(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const now = deps.now();
    const { email } = await consumeTicket(request, env, cfg, now, body, STUDENT_PAGES);

    if (!isAcademic(cfg, email)) {
        throw new HttpError(400, "not_academic");
    }

    return json(await grantStudent(cfg, env.DB, email, now));
}

async function startMaster(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const email = readEmail(body);
    const keyHash = await readMasterKey(body.key);

    return sendCode(request, env, deps, cfg, body, {
        purpose: "master",
        email,
        scope: codeScope("master", keyHash),
        precheck: async () => checkMasterEmail(await findMasterKey(env.DB, keyHash), email),
    });
}

async function verifyMaster(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const { email, code } = readEmailAndCode(body);
    const keyHash = await readMasterKey(body.key);
    const now = deps.now();

    await consumeCode(request, env, cfg, now, codeScope("master", keyHash), email, code);

    const status = await bindMasterKey(env.DB, await findMasterKey(env.DB, keyHash), email, now);
    return json({ status, email, plan: "master" });
}

/** POST /v1/master/ticket: the key page after Google or GitHub. */
async function ticketMaster(request: Request, env: Env, deps: Deps): Promise<Response> {
    const cfg = await loadConfig(env);
    const body = await readJson(request);
    const keyHash = await readMasterKey(body.key);
    const now = deps.now();
    const row = await findMasterKey(env.DB, keyHash);   // before the ticket is used up
    const { email } = await consumeTicket(request, env, cfg, now, body, MASTER_PAGES);
    const status = await bindMasterKey(env.DB, row, email, now);

    return json({ status, email, plan: "master" });
}

// MARK: - Admin endpoints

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

async function admin(request: Request, env: Env, deps: Deps): Promise<{ cfg: Config; now: number }> {
    const cfg = await loadConfig(env);
    const now = deps.now();

    await requireAdmin(request, env, cfg, now);
    return { cfg, now };
}

/** Lifetime Pro for a web sale or a gift (or back to free); can also reset the student years. */
async function adminGrant(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { cfg, now } = await admin(request, env, deps);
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

    const updated = (await findAccount(env.DB, email))!;
    const answer = await licenseAnswer(cfg, env.DB, updated, now);
    return json({ account: { ...answer.account, pro_source: updated.pro_source } });
}

async function adminAccount(request: Request, env: Env, deps: Deps, url: URL): Promise<Response> {
    const { cfg, now } = await admin(request, env, deps);
    const email = normalizeEmail(url.searchParams.get("email"));
    const account = email ? await findAccount(env.DB, email) : null;

    if (!account) {
        throw new HttpError(404, "not_found");
    }

    const sessions = await env.DB.prepare("SELECT COUNT(*) AS n FROM sessions WHERE account_id = ?1")
        .bind(account.id).first<{ n: number }>();
    const identities = await env.DB.prepare("SELECT provider FROM identities WHERE account_id = ?1 ORDER BY provider")
        .bind(account.id).all<{ provider: string }>();
    const keys = await env.DB.prepare("SELECT label FROM master_keys WHERE bound_email = ?1 ORDER BY label")
        .bind(account.email).all<{ label: string }>();
    const answer = await licenseAnswer(cfg, env.DB, account, now);

    return json({
        account: { ...answer.account, pro_source: account.pro_source, created_at: account.created_at },
        sessions: sessions?.n ?? 0,
        providers: identities.results.map((r) => r.provider),
        master_keys: keys.results.map((r) => r.label),
    });
}

async function adminListMasterKeys(request: Request, env: Env, deps: Deps): Promise<Response> {
    await admin(request, env, deps);

    const rows = await env.DB.prepare("SELECT * FROM master_keys ORDER BY label").all<MasterKeyRow>();
    return json({ keys: rows.results.map(publicMasterKey) });
}

/** Adds master keys as {label, sha256} pairs; labels that exist are left alone. */
async function adminAddMasterKeys(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { now } = await admin(request, env, deps);
    const body = await readJson(request);
    const keys = body.keys;

    if (!Array.isArray(keys) || keys.length === 0 || keys.length > MAX_ADMIN_KEYS) {
        throw new HttpError(400, "bad_request");
    }

    const statements = keys.map((key: unknown) => {
        const { label, sha256 } = (key ?? {}) as Record<string, unknown>;

        if (typeof label !== "string" || !LABEL_PATTERN.test(label) || typeof sha256 !== "string"
            || !HASH_PATTERN.test(sha256)) {
            throw new HttpError(400, "bad_request", { label: typeof label === "string" ? label.slice(0, 40) : null });
        }

        return env.DB.prepare(
            "INSERT INTO master_keys (label, key_hash, created_at) VALUES (?1, ?2, ?3) ON CONFLICT DO NOTHING",
        ).bind(label, sha256, now);
    });

    const results = await env.DB.batch(statements);
    const added = results.reduce((sum, r) => sum + (r.meta?.changes ?? 0), 0);

    return json({ added, skipped: keys.length - added });
}

function readLabel(body: Record<string, unknown>): string {
    if (typeof body.label !== "string" || !LABEL_PATTERN.test(body.label)) {
        throw new HttpError(400, "bad_request");
    }

    return body.label;
}

/** Links a key to an address (e.g. the App Review account), or frees it with "email": null. */
async function adminBindMasterKey(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { now } = await admin(request, env, deps);
    const body = await readJson(request);
    const label = readLabel(body);
    const email = body.email === null ? null : normalizeEmail(body.email);

    if (body.email !== null && !email) {
        throw new HttpError(400, "invalid_email");
    }

    const row = await env.DB.prepare(
        `UPDATE master_keys SET bound_email = ?2, bound_at = CASE WHEN ?2 IS NULL THEN NULL ELSE ?3 END
         WHERE label = ?1 RETURNING *`,
    ).bind(label, email, now).first<MasterKeyRow>();

    if (!row) {
        throw new HttpError(404, "not_found");
    }

    return json({ key: publicMasterKey(row) });
}

/** Revokes a key by its label ("revoked": false undoes it). */
async function adminRevokeMasterKey(request: Request, env: Env, deps: Deps): Promise<Response> {
    const { now } = await admin(request, env, deps);
    const body = await readJson(request);
    const label = readLabel(body);
    const revoke = body.revoked !== false;

    const row = await env.DB.prepare(
        "UPDATE master_keys SET revoked_at = CASE WHEN ?2 THEN ?3 ELSE NULL END WHERE label = ?1 RETURNING *",
    ).bind(label, revoke ? 1 : 0, now).first<MasterKeyRow>();

    if (!row) {
        throw new HttpError(404, "not_found");
    }

    return json({ key: publicMasterKey(row) });
}

async function publicKeys(env: Env): Promise<Response> {
    const cfg = await loadConfig(env);
    return json({ keys: [{ kid: cfg.signer.kid, alg: "EdDSA", crv: "Ed25519", x: cfg.signer.publicKey }] });
}

async function page(env: Env, path: PagePath): Promise<Response> {
    const cfg = await loadConfig(env);
    return webPage(path, { google: cfg.providers.google !== null, github: cfg.providers.github !== null });
}

async function route(request: Request, env: Env, deps: Deps, url: URL): Promise<Response> {
    const oauth = /^\/v1\/oauth\/(google|github)\/(start|callback)$/.exec(url.pathname);

    if (oauth && request.method === "GET") {
        const provider = oauth[1] as WebProvider;
        return oauth[2] === "start" ? oauthStart(request, env, deps, url, provider)
            : oauthCallback(env, deps, url, provider);
    }

    const pagePath = url.pathname.slice(1);

    if (request.method === "GET" && Object.hasOwn(PAGE_PATHS, pagePath)) {
        return page(env, pagePath as PagePath);
    }

    if (request.method === "GET" && Object.hasOwn(SITE_PATHS, pagePath)) {
        return site(request, env, pagePath);
    }

    if (url.pathname.startsWith("/v1/checkout/dev") && (await loadConfig(env)).checkout?.name === "dev") {
        if (request.method === "GET" && url.pathname === "/v1/checkout/dev") {
            return devCheckoutPage(url.searchParams.get("lang") === "en" ? "en" : "tr");
        }

        if (request.method === "POST" && url.pathname === "/v1/checkout/dev/pay") {
            return devPay(request, env, deps, url);
        }
    }

    switch (`${request.method} ${url.pathname}`) {
    case "GET /v1/health":
        return json({ ok: true, service: "netloom-license" });
    case "GET /v1/keys":
        return publicKeys(env);
    case "GET /v1/providers":
        return providerList(env, deps);
    case "POST /v1/auth/start":
        return startApp(request, env, deps);
    case "POST /v1/auth/verify":
        return verifyApp(request, env, deps);
    case "POST /v1/auth/ticket":
        return ticketApp(request, env, deps);
    case "POST /v1/auth/apple":
        return signInApple(request, env, deps);
    case "POST /v1/license/refresh":
        return refreshLicense(request, env, deps);
    case "POST /v1/account/logout":
        return logout(request, env, deps);
    case "POST /v1/account/delete":
        return deleteAccount(request, env, deps);
    case "GET /v1/account":
        return accountInfo(request, env, deps);
    case "POST /v1/account/sessions/revoke":
        return revokeSession(request, env, deps);
    case "POST /v1/checkout":
        return startCheckout(request, env, deps, url);
    case "POST /v1/checkout/webhook":
        return checkoutWebhook(request, env, deps);
    case "POST /v1/student/start":
        return startStudent(request, env, deps);
    case "POST /v1/student/verify":
        return verifyStudent(request, env, deps);
    case "POST /v1/student/ticket":
        return ticketStudent(request, env, deps);
    case "POST /v1/master/start":
        return startMaster(request, env, deps);
    case "POST /v1/master/verify":
        return verifyMaster(request, env, deps);
    case "POST /v1/master/ticket":
        return ticketMaster(request, env, deps);
    case "POST /v1/admin/grant":
        return adminGrant(request, env, deps);
    case "GET /v1/admin/account":
        return adminAccount(request, env, deps, url);
    case "GET /v1/admin/master-keys":
        return adminListMasterKeys(request, env, deps);
    case "POST /v1/admin/master-keys":
        return adminAddMasterKeys(request, env, deps);
    case "POST /v1/admin/master-keys/bind":
        return adminBindMasterKey(request, env, deps);
    case "POST /v1/admin/master-keys/revoke":
        return adminRevokeMasterKey(request, env, deps);
    }

    return json({ error: "not_found" }, 404);
}

export async function handle(request: Request, env: Env, deps: Deps): Promise<Response> {
    try {
        return await route(request, env, deps, new URL(request.url));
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

/** Daily: drops expired codes, sign-ins and tickets, old rate-limit windows and sessions unused for a year. */
export async function cleanup(db: D1Database, now: number): Promise<void> {
    await db.batch([
        db.prepare("DELETE FROM otp_codes WHERE expires_at <= ?1").bind(now),
        db.prepare("DELETE FROM oauth_states WHERE expires_at <= ?1").bind(now),
        db.prepare("DELETE FROM login_tickets WHERE expires_at <= ?1").bind(now),
        db.prepare("DELETE FROM rate_limits WHERE window_start <= ?1").bind(now - 86400),
        db.prepare("DELETE FROM sessions WHERE last_used_at <= ?1").bind(now - 400 * 86400),
    ]);
}
