// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Sign-in providers. Google and GitHub use the web flow with the code exchanged here, so their
// client secrets stay Worker secrets; Apple signs in natively in the app and sends its identity
// token. Each provider is off until its settings are present.

import { appleClientSecret, claimTrue, verifyIdToken } from "./jwt.ts";
import type { Fetch } from "./jwt.ts";
import type { Env } from "./types.ts";

export type WebProvider = "google" | "github";
export type Provider = WebProvider | "apple";

export class ProviderError extends Error {
    code: string;

    constructor(code: string, detail = "") {
        super(detail || code);
        this.code = code;
    }
}

export interface Identity {
    subject: string;
    /** verified address, lower case; null only when Apple left it out */
    email: string | null;
}

interface WebClient {
    clientId: string;
    secret: string;
}

export interface AppleClient {
    clientId: string;
    teamId: string;
    keyId: string;
    privateKey: string;
}

export interface Providers {
    google: WebClient | null;
    github: WebClient | null;
    apple: AppleClient | null;
}

export function providersFromEnv(env: Env): Providers {
    const web = (id?: string, secret?: string) => (id?.trim() && secret?.trim()
        ? { clientId: id.trim(), secret: secret.trim() } : null);
    const appleId = env.APPLE_CLIENT_ID?.trim();
    const apple = appleId && env.APPLE_TEAM_ID?.trim() && env.APPLE_KEY_ID?.trim() && env.APPLE_PRIVATE_KEY?.trim()
        ? { clientId: appleId, teamId: env.APPLE_TEAM_ID.trim(), keyId: env.APPLE_KEY_ID.trim(),
            privateKey: env.APPLE_PRIVATE_KEY }
        : null;

    return {
        google: web(env.GOOGLE_CLIENT_ID, env.GOOGLE_CLIENT_SECRET),
        github: web(env.GITHUB_CLIENT_ID, env.GITHUB_CLIENT_SECRET),
        apple,
    };
}

export function authorizeUrl(provider: WebProvider, client: WebClient, redirectUri: string, state: string): string {
    if (provider === "google") {
        const q = new URLSearchParams({ client_id: client.clientId, redirect_uri: redirectUri, response_type: "code",
                                        scope: "openid email", state, prompt: "select_account" });
        return `https://accounts.google.com/o/oauth2/v2/auth?${q}`;
    }

    const q = new URLSearchParams({ client_id: client.clientId, redirect_uri: redirectUri, scope: "user:email",
                                    state, allow_signup: "true" });
    return `https://github.com/login/oauth/authorize?${q}`;
}

async function postForm(fetcher: Fetch, url: string, form: Record<string, string>): Promise<Record<string, unknown>> {
    const response = await fetcher(url, {
        method: "POST",
        headers: { "content-type": "application/x-www-form-urlencoded", accept: "application/json" },
        body: new URLSearchParams(form).toString(),
    });
    const data = await response.json().catch(() => ({})) as Record<string, unknown>;

    if (!response.ok || typeof data.error === "string") {
        throw new ProviderError("provider_failed", `${url} answered ${response.status} ${String(data.error ?? "")}`);
    }

    return data;
}

const lower = (email: string) => email.trim().toLowerCase();

/** The signed-in user of a finished web flow. */
export async function webIdentity(provider: WebProvider, client: WebClient, code: string, redirectUri: string,
                                  fetcher: Fetch, now: number): Promise<Identity> {
    if (provider === "google") {
        const token = await postForm(fetcher, "https://oauth2.googleapis.com/token", {
            code, client_id: client.clientId, client_secret: client.secret, redirect_uri: redirectUri,
            grant_type: "authorization_code",
        });
        const claims = await verifyIdToken(String(token.id_token ?? ""), {
            jwksUrl: "https://www.googleapis.com/oauth2/v3/certs",
            issuers: ["https://accounts.google.com", "accounts.google.com"],
            audiences: [client.clientId],
            now,
        }, fetcher);

        if (!claims) {
            throw new ProviderError("provider_failed", "Google ID token did not verify");
        }

        if (typeof claims.email !== "string" || !claimTrue(claims.email_verified)) {
            throw new ProviderError("email_unverified");
        }

        return { subject: String(claims.sub), email: lower(claims.email) };
    }

    const token = await postForm(fetcher, "https://github.com/login/oauth/access_token", {
        code, client_id: client.clientId, client_secret: client.secret, redirect_uri: redirectUri,
    });
    const accessToken = String(token.access_token ?? "");

    if (!accessToken) {
        throw new ProviderError("provider_failed", "GitHub gave no access token");
    }

    // the token is used for these two reads only and never stored
    const headers = { authorization: `Bearer ${accessToken}`, accept: "application/vnd.github+json",
                      "user-agent": "netloom-license", "x-github-api-version": "2022-11-28" };
    const [userResponse, emailsResponse] = await Promise.all([
        fetcher("https://api.github.com/user", { headers }),
        fetcher("https://api.github.com/user/emails", { headers }),
    ]);

    if (!userResponse.ok || !emailsResponse.ok) {
        throw new ProviderError("provider_failed", `GitHub answered ${userResponse.status}/${emailsResponse.status}`);
    }

    const user = await userResponse.json() as { id?: number };
    const emails = await emailsResponse.json() as { email?: string; primary?: boolean; verified?: boolean }[];
    const primary = Array.isArray(emails) ? emails.find((e) => e.primary && e.verified && e.email) : undefined;

    if (typeof user.id !== "number") {
        throw new ProviderError("provider_failed", "GitHub user without an id");
    }

    if (!primary?.email) {
        throw new ProviderError("email_unverified");
    }

    return { subject: String(user.id), email: lower(primary.email) };
}

/**
 * Sign in with Apple: the identity token from the app. `nonceHash` is what the app put into the
 * request (SHA-256 hex of its random nonce), so a captured token cannot be replayed elsewhere.
 */
export async function appleIdentity(client: AppleClient, identityToken: string, nonceHash: string, fetcher: Fetch,
                                    now: number): Promise<Identity> {
    const claims = await verifyIdToken(identityToken, {
        jwksUrl: "https://appleid.apple.com/auth/keys",
        issuers: ["https://appleid.apple.com"],
        audiences: [client.clientId],
        now,
    }, fetcher);

    if (!claims || claims.nonce !== nonceHash) {
        throw new ProviderError("invalid_token");
    }

    const email = typeof claims.email === "string" && claimTrue(claims.email_verified) ? lower(claims.email) : null;
    return { subject: String(claims.sub), email };
}

/** Trades the app's authorization code for a refresh token, kept only to revoke it later. */
export async function appleRefreshToken(client: AppleClient, authorizationCode: string, fetcher: Fetch,
                                        now: number): Promise<string | null> {
    const secret = await appleClientSecret(client.teamId, client.keyId, client.clientId, client.privateKey, now);
    const token = await postForm(fetcher, "https://appleid.apple.com/auth/token", {
        client_id: client.clientId, client_secret: secret, code: authorizationCode, grant_type: "authorization_code",
    });

    return typeof token.refresh_token === "string" ? token.refresh_token : null;
}

/** Account deletion revokes Sign in with Apple too (App Review 5.1.1(v)). */
export async function appleRevoke(client: AppleClient, refreshToken: string, fetcher: Fetch,
                                  now: number): Promise<void> {
    const secret = await appleClientSecret(client.teamId, client.keyId, client.clientId, client.privateKey, now);
    const response = await fetcher("https://appleid.apple.com/auth/revoke", {
        method: "POST",
        headers: { "content-type": "application/x-www-form-urlencoded" },
        body: new URLSearchParams({ client_id: client.clientId, client_secret: secret, token: refreshToken,
                                    token_type_hint: "refresh_token" }).toString(),
    });

    if (!response.ok) {
        throw new ProviderError("provider_failed", `Apple revoke answered ${response.status}`);
    }
}
