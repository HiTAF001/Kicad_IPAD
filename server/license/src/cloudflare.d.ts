// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
// The part of the Workers TCP socket API (cloudflare:sockets) that src/smtp.ts uses.

declare module "cloudflare:sockets" {
    export function connect(address: { hostname: string; port: number },
                            options?: { secureTransport?: "off" | "on" | "starttls"; allowHalfOpen?: boolean }): {
        readable: ReadableStream<Uint8Array>;
        writable: WritableStream<Uint8Array>;
        opened: Promise<unknown>;
        closed: Promise<void>;
        close(): Promise<void>;
    };
}
