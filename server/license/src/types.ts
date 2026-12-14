// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// The parts of the Workers runtime this server uses (a subset of D1 and the send_email binding),
// so the code type-checks without @cloudflare/workers-types and runs on Node for the tests.

export interface D1Result<T = Record<string, unknown>> {
    results: T[];
    success: boolean;
    meta?: { changes?: number };
}

export interface D1PreparedStatement {
    bind(...values: unknown[]): D1PreparedStatement;
    first<T = Record<string, unknown>>(): Promise<T | null>;
    all<T = Record<string, unknown>>(): Promise<D1Result<T>>;
    run(): Promise<D1Result>;
}

export interface D1Database {
    prepare(query: string): D1PreparedStatement;
    batch(statements: D1PreparedStatement[]): Promise<D1Result[]>;
}

/** Cloudflare Email Service binding (send_email), structured form. */
export interface SendEmailBinding {
    send(message: {
        to: string;
        from: string | { email: string; name: string };
        subject: string;
        text?: string;
        html?: string;
    }): Promise<{ messageId: string }>;
}

export interface Env {
    DB: D1Database;
    /** send_email binding, only for EMAIL_PROVIDER = "cloudflare" */
    EMAIL?: SendEmailBinding;

    // vars (wrangler.toml)
    EMAIL_PROVIDER?: string;       // "smtp" | "resend" | "cloudflare" | "log" (log needs DEV_MODE = "1")
    MAIL_FROM?: string;            // "Netloom <code@example.com>"
    SMTP_HOST?: string;            // default smtp.gmail.com
    SMTP_PORT?: string;            // default 465 (TLS from the start)
    SMTP_USER?: string;            // the mailbox, e.g. a Gmail address
    STUDENT_MAX_YEARS?: string;    // how many yearly student grants one address can get
    ACADEMIC_EXTRA?: string;       // comma-separated school domains the built-in rules miss
    ACADEMIC_BLOCKED?: string;     // comma-separated domains never treated as schools
    REVIEW_EMAIL?: string;         // App Review demo account (no email is sent to it)
    DEV_MODE?: string;             // "1" = codes are logged (local development only)
    PUBLIC_URL?: string;           // https origin the providers redirect back to; default: the request's
    GOOGLE_CLIENT_ID?: string;     // Google OAuth client (Web application)
    GITHUB_CLIENT_ID?: string;     // GitHub OAuth App
    APPLE_CLIENT_ID?: string;      // the app's bundle ID for Sign in with Apple
    APPLE_TEAM_ID?: string;
    APPLE_KEY_ID?: string;         // the Sign in with Apple key (.p8)
    CHECKOUT_PROVIDER?: string;    // web sales: "" = closed; "dev" = local test checkout (DEV_MODE only)

    // secrets (wrangler secret put)
    LICENSE_SIGNING_KEY?: string;  // Ed25519 private key, PKCS#8 DER, base64 (npm run keygen)
    OTP_PEPPER?: string;           // random string mixed into every stored hash
    RESEND_API_KEY?: string;
    SMTP_PASSWORD?: string;        // e.g. a Gmail app password
    ADMIN_TOKEN?: string;          // grants for web sales and gifts (POST /v1/admin/grant)
    REVIEW_CODE?: string;          // fixed 6-digit code for REVIEW_EMAIL
    GOOGLE_CLIENT_SECRET?: string;
    GITHUB_CLIENT_SECRET?: string;
    APPLE_PRIVATE_KEY?: string;    // contents of the .p8 file
    CHECKOUT_WEBHOOK_SECRET?: string;  // the payment provider's webhook signing secret
}
