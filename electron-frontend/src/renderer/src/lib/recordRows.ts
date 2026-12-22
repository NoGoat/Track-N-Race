import type { DecodedRecord } from './decodeBinaryBatch'

// Rows from the engine's records (tnrp/BinaryRows.h, tag 6). A record carries
// the whole merged state of its family for one car, so a followed-driver
// record is the row as it stands, and the per-car families (timing,
// all_status, positions) are tables kept here by car: a record replaces its
// car's entry, and one without values removes the car. Seed records restate
// every car the engine holds in one batch, so a batch's seeds of a per-car
// family replace its whole table. Call takeChanged() after each batch.

const FOLLOWED_ROW_NAMES: Record<number, string> = {
  1: 'telemetry', 2: 'status', 3: 'damage', 4: 'lap', 11: 'motion', 12: 'motion_ex',
}
const PER_CAR_ROW_NAMES: Record<number, 'timing' | 'all_status' | 'positions'> = {
  7: 'timing', 9: 'all_status', 13: 'positions',
}

export interface RecordMessage {
  type: string
  ts: string
  session_time: number
  [field: string]: unknown
}

type CarEntry = Record<string, unknown> & { idx: number }

export class RecordRowState {
  private followed = -1
  private time = 0
  // Distinguishes each message for consumers that key on `ts`.
  private sequence = 0
  private readonly tables = new Map<number, Map<number, CarEntry>>()
  private readonly changed = new Set<number>()
  // The per-car families whose table this batch's seeds have replaced.
  private readonly seeded = new Set<number>()

  // Forgets every car; the next takeChanged() publishes the emptied tables.
  clear(): void {
    for (const rowType of this.tables.keys()) this.changed.add(rowType)
    this.tables.clear()
    this.seeded.clear()
    this.followed = -1
  }

  // The followed driver's row for a record of its families; null for a
  // per-car record, whose table takeChanged() publishes.
  apply(record: DecodedRecord): RecordMessage | null {
    const followedName = FOLLOWED_ROW_NAMES[record.rowType]
    if (followedName) {
      this.followed = record.car
      return {
        ...record.values,
        type: followedName,
        ts: this.nextTs(),
        session_time: record.session_time,
        player_idx: record.car,
      }
    }
    if (!PER_CAR_ROW_NAMES[record.rowType]) return null
    let table = this.tables.get(record.rowType)
    if (!table) {
      table = new Map()
      this.tables.set(record.rowType, table)
    }
    if (record.seed && !this.seeded.has(record.rowType)) {
      this.seeded.add(record.rowType)
      table.clear()
    }
    if (record.present === 0) table.delete(record.car)
    else table.set(record.car, { ...record.values, idx: record.car })
    this.time = record.session_time
    this.changed.add(record.rowType)
    return null
  }

  // Each per-car table records changed since the last call, as a whole
  // message ordered by car index.
  takeChanged(): RecordMessage[] {
    this.seeded.clear()
    if (this.changed.size === 0) return []
    const out: RecordMessage[] = []
    for (const rowType of this.changed) {
      const table = this.tables.get(rowType)
      const cars = table ? [...table.values()].sort((left, right) => left.idx - right.idx) : []
      out.push({
        type: PER_CAR_ROW_NAMES[rowType],
        ts: this.nextTs(),
        session_time: this.time,
        player_idx: this.followed,
        cars,
      })
    }
    this.changed.clear()
    return out
  }

  private nextTs(): string {
    return `r${++this.sequence}`
  }
}
