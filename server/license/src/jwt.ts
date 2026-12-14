// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// ID tokens from Apple and Google: RS256 signatures checked against the provider's JWKS, plus
// the ES256 client secret Apple wants for its token and revoke endpoints. WebCrypto only.

import { base64Decode, base64UrlEncode } from "./crypto.ts";

export type Fetch = (input: string, init?: RequestInit) => Promise<Response>;

const encoder = new TextEncoder();
const decoder = new TextDecoder();

interface Jwk {
    kty: string;
    kid?: string;
    alg?: string;
    n?: string;
    e?: string;
}

interface KeySet {
    keys: Map<string, CryptoKey>;
    fetchedAt: number;
}

const JWKS_TTL = 3600 * 1000;
const jwksCache = new Map<string, KeySet>();

/** Forget cached key sets (tests). */
export function clearJwksCache(): void {
    jwksCache.clear();
}

async function loadKeySet(url: string, fetcher: Fetch): Promise<KeySet> {
    const response = await fetcher(url, { headers: { accept: "application/json" } });

    if (!response.ok) {
        throw new Error(`JWKS ${url} answered ${response.status}`);
    }

    const body = await response.json() as { keys?: Jwk[] };
    const keys = new Map<string, CryptoKey>();

    for (const jwk of body.keys ?? []) {
        if (jwk.kty !== "RSA" || !jwk.kid || !jwk.n || !jwk.e || (jwk.alg && jwk.alg !== "RS256")) {
            continue;
        }

        keys.set(jwk.kid, await crypto.subtle.importKey("jwk", { kty: "RSA", n: jwk.n, e: jwk.e, ext: true },
                                                        { name: "RSASSA-PKCS1-v1_5", hash: "SHA-256" }, false,
                                                        ["verify"]));
    }

    const set = { keys, fetchedAt: Date.now() };
    jwksCache.set(url, set);
    return set;
}

async function findKey(url: string, kid: string, fetcher: Fetch): Promise<CryptoKey | null> {
    let set = jwksCache.get(url);

    if (!set || Date.now() - set.fetchedAt > JWKS_TTL) {
        set = await loadKeySet(url, fetcher);
    }

    let key = set.keys.get(kid);

    // keys rotate: one fresh fetch for an unknown kid, at most once a minute
    if (!key && Date.now() - set.fetchedAt > 60 * 1000) {
        set = await loadKeySet(url, fetcher);
        key = set.keys.get(kid);
    }

    return key ?? null;
}

export interface IdTokenRules {
    jwksUrl: string;
    issuers: string[];
    audiences: string[];
    /** seconds since 1970 */
    now: number;
}

/** Claims of a valid RS256 ID token, or null (bad signature, issuer, audience or time). */
export async function verifyIdToken(token: string, rules: IdTokenRules,
                                    fetcher: Fetch): Promise<Record<string, unknown> | null> {
    const parts = typeof token === "string" ? token.split(".") : [];

    if (parts.length !== 3 || token.length > 8192) {
        return null;
    }

    let header: { alg?: string; kid?: string };
    let claims: Record<string, unknown>;

    try {
        header = JSON.parse(decoder.decode(base64Decode(parts[0])));
        claims = JSON.parse(decoder.decode(base64Decode(parts[1])));
    } catch {
        return null;
    }

    if (header.alg !== "RS256" || typeof header.kid !== "string" || !claims || typeof claims !== "object") {
        return null;
    }

    const key = await findKey(rules.jwksUrl, header.kid, fetcher);

    if (!key) {
        return null;
    }

    const ok = await crypto.subtle.verify({ name: "RSASSA-PKCS1-v1_5" }, key,
                                          base64Decode(parts[2]) as BufferSource,
                                          encoder.encode(`${parts[0]}.${parts[1]}`));

    if (!ok) {
        return null;
    }

    const aud = claims.aud;
    const audiences = Array.isArray(aud) ? aud : [aud];
    const skew = 120;

    if (typeof claims.iss !== "string" || !rules.issuers.includes(claims.iss)
        || !audiences.some((a) => typeof a === "string" && rules.audiences.includes(a))
        || typeof claims.exp !== "number" || claims.exp + skew < rules.now
        || (typeof claims.iat === "number" && claims.iat - skew > rules.now)
        || typeof claims.sub !== "string" || !claims.sub) {
        return null;
    }

    return claims;
}

/** "true" or true (Apple sends both). */
export function claimTrue(value: unknown): boolean {
    return value === true || value === "true";
}

function pemBody(pem: string): Uint8Array {
    return base64Decode(pem.replace(/-----(BEGIN|END)[^-]*-----/g, "").replace(/\s+/g, ""));
}

/**
 * Apple's client secret: an ES256 JWT signed with the Sign in with Apple key (.p8). WebCrypto's
 * ECDSA signature is already r || s, the form JWS wants.
 */
export async function appleClientSecret(teamId: string, keyId: string, clientId: string, privateKeyPem: string,
                                        now: number): Promise<string> {
    const key = await crypto.subtle.importKey("pkcs8", pemBody(privateKeyPem) as BufferSource,
                                              { name: "ECDSA", namedCurve: "P-256" }, false, ["sign"]);
    const header = base64UrlEncode(encoder.encode(JSON.stringify({ alg: "ES256", kid: keyId })));
    const payload = base64UrlEncode(encoder.encode(JSON.stringify({
        iss: teamId, iat: now, exp: now + 300, aud: "https://appleid.apple.com", sub: clientId,
    })));
    const signature = await crypto.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, key,
                                               encoder.encode(`${header}.${payload}`));

    return `${header}.${payload}.${base64UrlEncode(signature)}`;
}
