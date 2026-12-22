package com.nogoat.tracknrace

import org.json.JSONArray
import org.json.JSONObject
import java.nio.ByteBuffer

/**
 * The record field tables (tnrp/BinaryRows.h recordSchemaJson()): each row
 * type's field names in wire order, and the fields whose rows hold a boolean.
 * Read from the native library, which owns them, on the first record.
 */
internal object RecordSchema {
    @Volatile
    private var fields: Array<List<String>?> = emptyArray()

    @Volatile
    private var booleans: Set<String> = emptySet()

    @Volatile
    private var tried = false

    private fun ensureLoaded() {
        if (tried) return
        synchronized(this) {
            if (tried) return
            tried = true
            runCatching { load(NativeTelemetry.nativeRecordSchemaJson()) }
        }
    }

    fun load(json: String) {
        val root = JSONObject(json)
        val byType = root.getJSONObject("fields")
        val table = arrayOfNulls<List<String>>(32)
        for (key in byType.keys()) {
            val rowType = key.toIntOrNull() ?: continue
            if (rowType !in table.indices) continue
            val names = byType.getJSONArray(key)
            table[rowType] = List(names.length()) { names.getString(it) }
        }
        val bools = root.optJSONArray("bool") ?: JSONArray()
        booleans = (0 until bools.length()).map { bools.getString(it) }.toSet()
        fields = table
    }

    fun fieldsOf(rowType: Int): List<String>? {
        ensureLoaded()
        return fields.getOrNull(rowType)
    }

    fun isBoolean(name: String): Boolean = name in booleans
}

/**
 * One record (tag 6): the whole merged state of a row family for one car.
 * [values] holds a field's value by its position in the schema, NaN where the
 * record has none; a record with no values ([present] 0) withdraws the car.
 */
internal class DecodedRecord(
    val rowType: Int,
    val car: Int,
    val seed: Boolean,
    val sessionTime: Float,
    val fields: List<String>,
    val values: FloatArray,
    val present: Int,
) {
    fun value(name: String): Float {
        val index = fields.indexOf(name)
        return if (index >= 0) values[index] else Float.NaN
    }

    /** The record as the JSON row of its family, without the fields it lacks. */
    fun fieldsInto(row: JSONObject): JSONObject {
        for (index in fields.indices) {
            val value = values[index]
            if (value.isNaN()) continue
            val name = fields[index]
            if (RecordSchema.isBoolean(name)) row.put(name, value != 0f) else row.put(name, value.toDouble())
        }
        return row
    }

    companion object {
        const val TAG = 6
        private const val HEADER_PAYLOAD_BYTES = 15
        private const val SEED = 0x01

        /** Reads one record after its tag; null when it is malformed or its row type unknown. */
        fun read(buffer: ByteBuffer): DecodedRecord? {
            if (buffer.remaining() < HEADER_PAYLOAD_BYTES) return null
            val rowType = buffer.get().toInt() and 0xff
            val car = buffer.get().toInt() and 0xff
            val flags = buffer.get().toInt() and 0xff
            val sessionTime = buffer.float
            val presence = buffer.long
            val fields = RecordSchema.fieldsOf(rowType) ?: return null
            if (fields.size < 64 && presence ushr fields.size != 0L) return null
            val count = java.lang.Long.bitCount(presence)
            if (buffer.remaining() < count * 4) return null
            val values = FloatArray(fields.size) { Float.NaN }
            for (index in fields.indices) {
                if (presence and (1L shl index) != 0L) values[index] = buffer.float
            }
            return DecodedRecord(rowType, car, flags and SEED != 0, sessionTime, fields, values, count)
        }
    }
}

/**
 * Rows from records. A followed-driver record is its row whole; the per-car
 * families (timing, all_status, positions) are tables kept here by car: a
 * record replaces its car, one without values removes it. Seed records
 * restate every car the engine holds in one batch, so a batch's seeds of a
 * per-car family replace its table. Call [takeChanged] after each batch.
 */
internal class RecordRowState {
    var followed = -1
        private set
    private var time = 0f
    private val tables = HashMap<Int, java.util.TreeMap<Int, DecodedRecord>>()
    private val changed = LinkedHashSet<Int>()
    private val seeded = HashSet<Int>()

    fun clear() {
        changed.addAll(tables.keys)
        tables.clear()
        seeded.clear()
        followed = -1
    }

    /** The followed driver's JSON row for a record of its families; null for a per-car record. */
    fun apply(record: DecodedRecord): JSONObject? {
        val followedName = FOLLOWED_ROW_NAMES[record.rowType]
        if (followedName != null) {
            followed = record.car
            return record.fieldsInto(
                JSONObject()
                    .put("type", followedName)
                    .put("session_time", record.sessionTime.toDouble())
                    .put("player_idx", record.car),
            )
        }
        if (record.rowType !in PER_CAR_ROW_NAMES) return null
        val table = tables.getOrPut(record.rowType) { java.util.TreeMap() }
        if (record.seed && seeded.add(record.rowType)) table.clear()
        if (record.present == 0) table.remove(record.car) else table[record.car] = record
        time = record.sessionTime
        changed.add(record.rowType)
        return null
    }

    /** The cars of a per-car family, by index. */
    fun cars(rowType: Int): Collection<DecodedRecord> = tables[rowType]?.values ?: emptyList()

    /** The per-car families records changed since the last call. */
    fun takeChanged(): Set<Int> {
        seeded.clear()
        if (changed.isEmpty()) return emptySet()
        val out = LinkedHashSet(changed)
        changed.clear()
        return out
    }

    /** A per-car family's table as its whole JSON row. */
    fun tableRow(rowType: Int): JSONObject {
        val cars = JSONArray()
        for (record in cars(rowType)) cars.put(record.fieldsInto(JSONObject().put("idx", record.car)))
        return JSONObject()
            .put("type", PER_CAR_ROW_NAMES[rowType])
            .put("session_time", time.toDouble())
            .put("player_idx", followed)
            .put("cars", cars)
    }

    companion object {
        const val ROW_TELEMETRY = 1
        const val ROW_MOTION = 11
        const val ROW_MOTION_EX = 12
        const val ROW_TIMING = 7
        const val ROW_ALL_STATUS = 9
        const val ROW_POSITIONS = 13

        private val FOLLOWED_ROW_NAMES = mapOf(
            1 to "telemetry", 2 to "status", 3 to "damage", 4 to "lap", 11 to "motion", 12 to "motion_ex",
        )
        private val PER_CAR_ROW_NAMES = mapOf(ROW_TIMING to "timing", ROW_ALL_STATUS to "all_status", ROW_POSITIONS to "positions")
    }
}
