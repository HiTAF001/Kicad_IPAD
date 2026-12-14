// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Small helpers on WebCrypto (the same API in Workers and in Node 24): random codes and tokens,
// SHA-256, base64url, constant-time comparison and Ed25519-signed licence tokens.

const encoder = new TextEncoder();

export function randomBytes(count: number): Uint8Array {
    const bytes = new Uint8Array(count);
    crypto.getRandomValues(bytes);
    return bytes;
}

/** A uniformly distributed decimal code (rejection sampling, so no modulo bias). */
export function randomCode(digits = 6): string {
    const range = 10 ** digits;
    const accept = Math.floor(0x1_0000_0000 / range) * range;
    const word = new Uint32Array(1);

    for (;;) {
        crypto.getRandomValues(word);

        if (word[0] < accept) {
            return String(word[0] % range).padStart(digits, "0");
        }
    }
}

export function toHex(bytes: ArrayBuffer | Uint8Array): string {
    const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    let out = "";

    for (const b of view) {
        out += b.toString(16).padStart(2, "0");
    }

    return out;
}

export async function sha256Hex(text: string): Promise<string> {
    return toHex(await crypto.subtle.digest("SHA-256", encoder.encode(text)));
}

/** base64url SHA-256: the challenge that goes with a verifier (as in PKCE). */
export async function sha256Base64Url(text: string): Promise<string> {
    return base64UrlEncode(await crypto.subtle.digest("SHA-256", encoder.encode(text)));
}

export function base64UrlEncode(bytes: ArrayBuffer | Uint8Array): string {
    const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
    let binary = "";

    for (const b of view) {
        binary += String.fromCharCode(b);
    }

    return btoa(binary).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

export function base64Decode(text: string): Uint8Array {
    const normal = text.replace(/-/g, "+").replace(/_/g, "/").replace(/\s+/g, "");
    const padded = normal + "=".repeat((4 - (normal.length % 4)) % 4);
    const binary = atob(padded);
    const out = new Uint8Array(binary.length);

    for (let i = 0; i < binary.length; i++) {
        out[i] = binary.charCodeAt(i);
    }

    return out;
}

const SEP = String.fromCharCode(0);

function sealKey(secret: string, purpose: string): Promise<CryptoKey> {
    return crypto.subtle.digest("SHA-256", encoder.encode(["seal", purpose, secret].join(SEP)))
        .then((raw) => crypto.subtle.importKey("raw", raw, { name: "AES-GCM" }, false, ["encrypt", "decrypt"]));
}

/** AES-GCM with a key derived from `secret` and `purpose`; base64url(iv || ciphertext). */
export async function sealText(secret: string, purpose: string, text: string): Promise<string> {
    const iv = randomBytes(12);
    const sealed = await crypto.subtle.encrypt({ name: "AES-GCM", iv: iv as BufferSource },
                                               await sealKey(secret, purpose), encoder.encode(text));
    const out = new Uint8Array(iv.length + sealed.byteLength);

    out.set(iv);
    out.set(new Uint8Array(sealed), iv.length);
    return base64UrlEncode(out);
}

/** The text sealed by sealText, or null when it does not open with this secret. */
export async function openText(secret: string, purpose: string, sealed: string): Promise<string | null> {
    try {
        const bytes = base64Decode(sealed);

        if (bytes.length < 12 + 16 + 1) {
            return null;
        }

        const plain = await crypto.subtle.decrypt({ name: "AES-GCM", iv: bytes.slice(0, 12) as BufferSource },
                                                  await sealKey(secret, purpose), bytes.slice(12) as BufferSource);
        return new TextDecoder().decode(plain);
    } catch {
        return null;
    }
}

/** Compares two strings in time that depends only on their lengths. */
export function timingSafeEqual(a: string, b: string): boolean {
    const length = Math.max(a.length, b.length);
    let diff = a.length ^ b.length;

    for (let i = 0; i < length; i++) {
        diff |= (a.charCodeAt(i) || 0) ^ (b.charCodeAt(i) || 0);
    }

    return diff === 0;
}

export interface SigningKey {
    key: CryptoKey;
    /** public key, raw 32 bytes, base64url (what the app embeds) */
    publicKey: string;
    /** first 16 hex digits of SHA-256 of the raw public key */
    kid: string;
}

const keyCache = new Map<string, Promise<SigningKey>>();

/** Imports the Ed25519 private key (PKCS#8 DER, base64) once per isolate. */
export function loadSigningKey(pkcs8Base64: string): Promise<SigningKey> {
    let cached = keyCache.get(pkcs8Base64);

    if (!cached) {
        cached = importSigningKey(pkcs8Base64);
        keyCache.set(pkcs8Base64, cached);
        cached.catch(() => keyCache.delete(pkcs8Base64));
    }

    return cached;
}

async function importSigningKey(pkcs8Base64: string): Promise<SigningKey> {
    const der = base64Decode(pkcs8Base64.trim());
    const extractable = await crypto.subtle.importKey("pkcs8", der as BufferSource, { name: "Ed25519" }, true,
                                                      ["sign"]);
    const jwk = await crypto.subtle.exportKey("jwk", extractable) as JsonWebKey;

    if (!jwk.x) {
        throw new Error("LICENSE_SIGNING_KEY is not an Ed25519 private key");
    }

    const key = await crypto.subtle.importKey("pkcs8", der as BufferSource, { name: "Ed25519" }, false, ["sign"]);
    const raw = base64Decode(jwk.x);

    return { key, publicKey: base64UrlEncode(raw), kid: (await sha256HexBytes(raw)).slice(0, 16) };
}

async function sha256HexBytes(bytes: Uint8Array): Promise<string> {
    return toHex(await crypto.subtle.digest("SHA-256", bytes as BufferSource));
}

/** A JWT signed with EdDSA (Ed25519): header.payload.signature, all base64url. */
export async function signToken(payload: Record<string, unknown>, signer: SigningKey): Promise<string> {
    const header = base64UrlEncode(encoder.encode(JSON.stringify({ alg: "EdDSA", typ: "JWT", kid: signer.kid })));
    const body = base64UrlEncode(encoder.encode(JSON.stringify(payload)));
    const input = `${header}.${body}`;
    const signature = await crypto.subtle.sign({ name: "Ed25519" }, signer.key, encoder.encode(input));

    return `${input}.${base64UrlEncode(signature)}`;
}

/** Checks a token against a raw public key (base64url); returns the payload or null. */
export async function verifyToken(token: string, publicKey: string): Promise<Record<string, unknown> | null> {
    const parts = token.split(".");

    if (parts.length !== 3) {
        return null;
    }

    const key = await crypto.subtle.importKey("raw", base64Decode(publicKey) as BufferSource, { name: "Ed25519" },
                                              false, ["verify"]);
    const ok = await crypto.subtle.verify({ name: "Ed25519" }, key, base64Decode(parts[2]) as BufferSource,
                                          encoder.encode(`${parts[0]}.${parts[1]}`));

    if (!ok) {
        return null;
    }

    return JSON.parse(new TextDecoder().decode(base64Decode(parts[1])));
}
