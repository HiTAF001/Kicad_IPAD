// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// An in-memory D1 stand-in on node:sqlite for the tests. D1 is SQLite too, so the SQL (?1 style
// parameters, ON CONFLICT, RETURNING, foreign keys) behaves the same; batch() runs in a transaction
// as in D1.

import { readdirSync, readFileSync } from "node:fs";
import { DatabaseSync } from "node:sqlite";
import type { D1Database, D1PreparedStatement, D1Result } from "../src/types.ts";

type Row = Record<string, unknown>;

class Statement implements D1PreparedStatement {
    db: DatabaseSync;
    sql: string;
    params: unknown[];

    constructor(db: DatabaseSync, sql: string, params: unknown[] = []) {
        this.db = db;
        this.sql = sql;
        this.params = params;
    }

    bind(...values: unknown[]): D1PreparedStatement {
        for (const v of values) {
            if (v === undefined || typeof v === "boolean" || typeof v === "object" && v !== null) {
                throw new TypeError(`D1 cannot bind ${typeof v}`);   // keeps the code honest about D1 types
            }
        }

        return new Statement(this.db, this.sql, values);
    }

    rows(): Row[] {
        return this.db.prepare(this.sql).all(...(this.params as never[])) as Row[];
    }

    runSync(): D1Result {
        const result = this.db.prepare(this.sql).run(...(this.params as never[]));
        return { results: [], success: true, meta: { changes: Number(result.changes) } };
    }

    async first<T = Row>(): Promise<T | null> {
        return (this.rows()[0] as T | undefined) ?? null;
    }

    async all<T = Row>(): Promise<D1Result<T>> {
        return { results: this.rows() as T[], success: true, meta: {} };
    }

    async run(): Promise<D1Result> {
        return this.runSync();
    }
}

export class SqliteD1 implements D1Database {
    db: DatabaseSync;

    constructor() {
        this.db = new DatabaseSync(":memory:");
        this.db.exec("PRAGMA foreign_keys = ON");

        const dir = new URL("../migrations/", import.meta.url);

        for (const name of readdirSync(dir).filter((n) => n.endsWith(".sql")).sort()) {
            this.db.exec(readFileSync(new URL(name, dir), "utf8"));
        }
    }

    prepare(query: string): D1PreparedStatement {
        return new Statement(this.db, query);
    }

    async batch(statements: D1PreparedStatement[]): Promise<D1Result[]> {
        this.db.exec("BEGIN");

        try {
            const results = statements.map((s) => (s as Statement).runSync());
            this.db.exec("COMMIT");
            return results;
        } catch (error) {
            this.db.exec("ROLLBACK");
            throw error;
        }
    }

    /** Raw rows for checks on what is stored. */
    dump(table: string): Row[] {
        return this.db.prepare(`SELECT * FROM ${table}`).all() as Row[];
    }
}
