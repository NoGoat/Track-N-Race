package com.nogoat.tracknrace

import org.json.JSONObject

// A row leaves out a value its source does not have or has withdrawn, which
// is not zero. These return null for an absent or JSON-null field.

internal fun JSONObject.optionalInt(name: String): Int? =
    if (!has(name) || isNull(name)) null else optInt(name)

internal fun JSONObject.optionalDouble(name: String): Double? =
    if (!has(name) || isNull(name)) null else optDouble(name).takeUnless { it.isNaN() }

internal fun JSONObject.optionalBoolean(name: String): Boolean? =
    if (!has(name) || isNull(name)) null else optBoolean(name)
