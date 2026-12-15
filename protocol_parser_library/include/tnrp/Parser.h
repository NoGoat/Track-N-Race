#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "tnrp/Capabilities.h"
#include "tnrp/Config.h"

namespace tnrp {

// Pure decode layer: format detection + manual override + debounce + rate
// limiting + dispatch to the versioned F1_24/F1_25 parsers. Holds no I/O and no
// Qt; it is the consolidated equivalent of the Electron protocolDispatcher.ts
// and the native MainWindow::processPacket front half.
//
// Persistence of the last-detected format is intentionally NOT done here — the
// engine surfaces protocol_status control rows and the host (Electron) persists
// them. This keeps the parser a pure function of its inputs + override state.
class Parser {
public:
    // A tyre set's wear and life_span when it was first seen this session,
    // per car and set. The versioned parsers derive session wear per lap.
    struct TyreSetBaseline {
        bool seen = false;
        int  compound = 0;
        int  wear = 0;
        int  lifeSpan = 0;
    };
    using TyreSetBaselines = std::array<std::array<TyreSetBaseline, 20>, 24>;

    explicit Parser(Override ovr = Override::Auto,
                    TeamColorOverrides teamColorOverrides = {});

    void setOverride(Override ovr);
    void setTeamColorOverrides(TeamColorOverrides overrides);
    Override override_() const { return override_v_; }

    // Format the parser is currently routing with (null == nothing detected yet,
    // represented as 0). Used by the engine to feed the writer's session rotation.
    uint16_t activeFormat() const { return activeFormat_; }
    // The format whose rules the session is presented with (protocol_status's
    // presentation_format); 0 before any packet.
    uint16_t displayFormat() const {
        return tnrp::presentationFormat(activeFormat_, regulations2026_, formula_);
    }

    struct Result {
        bool                     dropped    = false;  // invalid format or duplicate frame
        uint16_t                 format     = 0;      // effective format used (2024/2025)
        uint8_t                  packetId   = 0;
        uint64_t                 sessionUid = 0;      // header identity shared by every session packet
        float                    sessionTime = -1.0f;
        std::optional<float>     rewindSessionTime;
        std::optional<uint32_t>  rewindFrameIdentifier;
        std::vector<std::string> rows;                // cold rows: serialised JSON (record + live)
        std::vector<std::string> control;             // serialised protocol_status / protocol_warning
        std::vector<std::string> hotJson;             // hot rows as JSON (only when wantHotJson)
        std::vector<uint8_t>     binary;              // hot rows packed for the live binary channel
    };

    // Decode one raw UDP datagram. `ts` is the ISO timestamp to stamp on rows.
    // `wantHotJson` (true == logging on) makes the hot 60 Hz rows additionally
    // serialised to JSON in `hotJson` so they can be recorded; the binary form is
    // always produced for the live channel. Packet cadence is controlled by the
    // game's UDP send-rate setting; the parser does not wall-clock throttle it.
    Result feed(const uint8_t* data, int length, const std::string& ts,
                bool wantHotJson, uint32_t outputRowMask = 0xFFFFFFFFu);

    // The current protocol_status control row as a serialised JSON string.
    // The engine emits this on construction and after setOverride.
    std::string statusRow() const;

    // protocol_status row for a fixed packet format, independent of any live
    // parser state. Playback uses this to label a recorded clip with its own
    // format's i18n catalog / capabilities / aero mode, and with the RPM axis
    // its player car's peak RPM gives.
    static std::string statusRowForFormat(uint16_t format,
                                          std::optional<int> formula = std::nullopt,
                                          std::optional<bool> regulations2026 = std::nullopt,
                                          float peakRpm = 0.0f);

    // Reset duplicate-frame / debounce state (e.g. on UDP restart).
    void reset();

private:
    Override  override_v_        = Override::Auto;
    TeamColorOverrides teamColorOverrides_;
    uint16_t  detectedFormat_    = 0;
    uint16_t  activeFormat_      = 0;
    std::optional<int> formula_;
    // Car Telemetry 2 m_2026Regulations, once a 2026 packet has carried it.
    std::optional<bool> regulations2026_;
    uint16_t  debounceCandidate_ = 0;
    int       debounceCount_     = 0;

    bool      warnActive_  = false;
    uint16_t  warnForced_  = 0;

    // Fixed tables indexed by packetId (0..15) for exact duplicate-frame checks.
    std::array<uint32_t, 16> lastFrameId_{};
    std::array<bool,     16> haveFrameId_{};

    // Roster/access are parser state, scoped to this session and parser instance.
    std::array<bool, 24> knownCars_{};
    std::array<std::optional<int>, 24> telemetryAccess_{};
    TyreSetBaselines tyreSetBaselines_{};
    std::optional<uint64_t> rosterSessionUid_;
    uint16_t rosterFormat_{};
    // The player car's highest engine RPM this session and the RPM axis it
    // gives (tnrp/RpmAxis.h); the axis only steps up until the session changes.
    float peakRpm_{};
    int rpmAxisMax_{16000};

    uint16_t effectiveFormat(uint16_t incoming) const;
};

} // namespace tnrp
