// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// A minimal SMTP client for sending the code emails through a mailbox such as Gmail (port 465,
// TLS from the start, AUTH PLAIN with an app password). It runs on Workers TCP sockets
// (cloudflare:sockets; only port 25 is blocked there) and on any socket factory in the tests.

export interface SmtpSocket {
    readable: ReadableStream<Uint8Array>;
    writable: WritableStream<Uint8Array>;
    close(): Promise<void>;
}

export type SocketFactory = (host: string, port: number) => Promise<SmtpSocket>;

export interface SmtpConfig {
    host: string;
    port: number;
    user: string;
    password: string;
    fromName: string;
    fromAddress: string;
}

export interface SmtpMessage {
    to: string;
    subject: string;
    text: string;
    html: string;
}

const encoder = new TextEncoder();
const decoder = new TextDecoder();

function base64(bytes: Uint8Array): string {
    let binary = "";

    for (let i = 0; i < bytes.length; i += 0x8000) {
        binary += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
    }

    return btoa(binary);
}

function wrap76(text: string): string {
    return text.replace(/.{1,76}/g, "$&\r\n");
}

/** A header value, as RFC 2047 encoded words when it is not plain ASCII. */
export function encodeHeader(value: string): string {
    if (/^[\x20-\x7e]*$/.test(value)) {
        return value;
    }

    // encoded words of at most 75 characters: 45 bytes of UTF-8 each, never splitting a character
    const words: string[] = [];
    let chunk: number[] = [];

    for (const ch of value) {
        const bytes = encoder.encode(ch);

        if (chunk.length + bytes.length > 45) {
            words.push(`=?UTF-8?B?${base64(new Uint8Array(chunk))}?=`);
            chunk = [];
        }

        chunk.push(...bytes);
    }

    if (chunk.length) {
        words.push(`=?UTF-8?B?${base64(new Uint8Array(chunk))}?=`);
    }

    return words.join("\r\n ");
}

function randomToken(): string {
    const bytes = new Uint8Array(12);
    crypto.getRandomValues(bytes);
    return Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
}

/** The whole message (headers and a text + HTML body), CRLF line ends. */
export function buildMessage(cfg: SmtpConfig, message: SmtpMessage, date: Date): string {
    const boundary = `netloom_${randomToken()}`;
    const domain = cfg.fromAddress.split("@")[1] ?? "localhost";
    const body = (type: string, content: string) => [
        `--${boundary}`,
        `Content-Type: ${type}; charset=UTF-8`,
        "Content-Transfer-Encoding: base64",
        "",
        wrap76(base64(encoder.encode(content))).trimEnd(),
    ].join("\r\n");

    return [
        `From: ${encodeHeader(cfg.fromName)} <${cfg.fromAddress}>`,
        `To: <${message.to}>`,
        `Subject: ${encodeHeader(message.subject)}`,
        `Date: ${date.toUTCString()}`,
        `Message-ID: <${randomToken()}@${domain}>`,
        "MIME-Version: 1.0",
        "Auto-Submitted: auto-generated",
        `Content-Type: multipart/alternative; boundary="${boundary}"`,
        "",
        body("text/plain", message.text),
        body("text/html", message.html),
        `--${boundary}--`,
        "",
    ].join("\r\n");
}

class Conversation {
    reader: ReadableStreamDefaultReader<Uint8Array>;
    writer: WritableStreamDefaultWriter<Uint8Array>;
    buffer = "";

    constructor(socket: SmtpSocket) {
        this.reader = socket.readable.getReader();
        this.writer = socket.writable.getWriter();
    }

    async line(): Promise<string> {
        for (;;) {
            const end = this.buffer.indexOf("\n");

            if (end >= 0) {
                const line = this.buffer.slice(0, end).replace(/\r$/, "");
                this.buffer = this.buffer.slice(end + 1);
                return line;
            }

            const { value, done } = await this.reader.read();

            if (done) {
                throw new Error("SMTP server closed the connection");
            }

            this.buffer += decoder.decode(value, { stream: true });

            if (this.buffer.length > 65536) {
                throw new Error("SMTP reply too long");
            }
        }
    }

    /** One reply (multi-line replies use "250-" until the last "250 "); checks its code. */
    async expect(step: string, ...codes: number[]): Promise<void> {
        for (;;) {
            const line = await this.line();
            const match = /^(\d{3})([ -])/.exec(line + " ");

            if (!match) {
                throw new Error(`SMTP ${step}: unexpected reply`);
            }

            if (match[2] === " ") {
                const code = Number(match[1]);

                if (!codes.includes(code)) {
                    throw new Error(`SMTP ${step} answered ${code}: ${line.slice(4, 160)}`);
                }

                return;
            }
        }
    }

    async send(text: string): Promise<void> {
        await this.writer.write(encoder.encode(text + "\r\n"));
    }
}

/** Sends one message; throws on any refusal. The password never appears in errors. */
export async function sendSmtp(open: SocketFactory, cfg: SmtpConfig, message: SmtpMessage, date = new Date(),
                               timeoutMs = 20000): Promise<void> {
    if (/[\r\n<>]/.test(message.to + cfg.fromAddress)) {
        throw new Error("SMTP: bad address");
    }

    const socket = await open(cfg.host, cfg.port);
    let timer: ReturnType<typeof setTimeout> | undefined;

    const talk = async () => {
        const c = new Conversation(socket);
        await c.expect("greeting", 220);
        await c.send("EHLO netloom-license");
        await c.expect("EHLO", 250);
        await c.send("AUTH PLAIN " + base64(encoder.encode(`\u0000${cfg.user}\u0000${cfg.password}`)));
        await c.expect("AUTH", 235);
        await c.send(`MAIL FROM:<${cfg.fromAddress}>`);
        await c.expect("MAIL FROM", 250);
        await c.send(`RCPT TO:<${message.to}>`);
        await c.expect("RCPT TO", 250, 251);
        await c.send("DATA");
        await c.expect("DATA", 354);

        // dot-stuffing: a line that starts with "." gets another one
        const data = buildMessage(cfg, message, date).replace(/\r\n$/, "").split("\r\n")
            .map((l) => (l.startsWith(".") ? "." + l : l)).join("\r\n");
        await c.send(data + "\r\n.");
        await c.expect("message", 250);
        await c.send("QUIT");
        await c.expect("QUIT", 221).catch(() => undefined);
    };

    try {
        await Promise.race([
            talk(),
            new Promise<never>((_, reject) => {
                timer = setTimeout(() => reject(new Error("SMTP timed out")), timeoutMs);
            }),
        ]);
    } finally {
        clearTimeout(timer);
        await socket.close().catch(() => undefined);
    }
}

/** Workers TCP socket with TLS from the start (port 465). */
export const workersSocket: SocketFactory = async (host, port) => {
    const { connect } = await import("cloudflare:sockets");
    return connect({ hostname: host, port }, { secureTransport: "on", allowHalfOpen: false });
};
