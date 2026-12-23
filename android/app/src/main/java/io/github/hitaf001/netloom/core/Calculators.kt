// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

package io.github.hitaf001.netloom.core

import org.json.JSONArray
import org.json.JSONObject

/**
 * A small calculator (KiCad's PCB calculator and a few more). The tools, their fields and results come from
 * the core (core/src/calc_tools.cpp); matches `CalculatorTool` in `App/CalculatorViews.swift`.
 */
data class CalculatorTool(
    val id: String,
    val name: String,
    val note: String,
    val fields: List<Field>,
) {
    enum class Kind { NUMBER, VALUE, TEXT, CHOICE }

    data class Field(
        val key: String,
        val label: String,
        val unit: String,
        val value: String,
        val kind: Kind,
        val choices: List<String>,
    )

    companion object {
        /** In the language of the app. */
        fun all(): List<CalculatorTool> = JSONArray(NativeCore.calcToolsJson()).objects().map { tool ->
            CalculatorTool(
                id = tool.getString("id"),
                name = tool.getString("name"),
                note = tool.getString("note"),
                fields = tool.getJSONArray("fields").objects().map { f ->
                    val choices = f.getJSONArray("choices")
                    Field(
                        key = f.getString("key"),
                        label = f.getString("label"),
                        unit = f.getString("unit"),
                        value = f.getString("value"),
                        kind = when (f.getString("kind")) {
                            "value" -> Kind.VALUE
                            "text" -> Kind.TEXT
                            "choice" -> Kind.CHOICE
                            else -> Kind.NUMBER
                        },
                        choices = List(choices.length()) { choices.getString(it) },
                    )
                },
            )
        }
    }
}

/** What a calculator says to the texts in its fields. */
data class CalculatorResult(
    val error: String,
    /** Fields that count with the chosen options. */
    val used: List<Boolean>,
    val rows: List<Row>,
) {
    enum class Kind { RESULT, HEADING, NOTE }

    /** color: 0xRRGGBB of a colour band, or -1. */
    data class Row(val kind: Kind, val label: String, val value: String, val color: Int)

    companion object {
        fun of(tool: Int, values: List<String>): CalculatorResult {
            val o = JSONObject(NativeCore.calcToolRunJson(tool, values.toTypedArray()))
            val used = o.getJSONArray("used")
            return CalculatorResult(
                error = o.getString("error"),
                used = List(used.length()) { used.getBoolean(it) },
                rows = o.getJSONArray("rows").objects().map { r ->
                    Row(
                        kind = when (r.getString("kind")) {
                            "heading" -> Kind.HEADING
                            "note" -> Kind.NOTE
                            else -> Kind.RESULT
                        },
                        label = r.getString("label"),
                        value = r.getString("value"),
                        color = r.getInt("color"),
                    )
                },
            )
        }
    }
}

private fun JSONArray.objects(): List<JSONObject> = List(length()) { getJSONObject(it) }
