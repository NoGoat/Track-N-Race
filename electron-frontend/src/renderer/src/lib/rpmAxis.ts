import { useTelemetryStore } from '../stores/telemetryStore'
import { useSecondaryLapState } from './chartSplit'

// Top of every RPM axis: 16k, or 20k/24k once the session's player car goes
// past the one below. The engine picks it (tnrp/RpmAxis.h) and ships it on
// protocol_status; live it only steps up until the session changes.
export const RPM_AXIS_DEFAULT = 16000

/** The higher of two files' axis tops, so A's and B's halves share one scale. */
export function sharedRpmAxisMax(primary: number, secondary: number | null | undefined): number {
  return secondary && secondary > primary ? secondary : primary
}

/** File A's axis; with a second file open, the higher of A's and B's, on both halves. */
export function useRpmAxisMax(): number {
  const primary = useTelemetryStore(state => state.protocolStatus?.rpm_axis_max ?? RPM_AXIS_DEFAULT)
  const secondary = useSecondaryLapState()
  return sharedRpmAxisMax(primary, secondary?.file.rpmAxisMax)
}
