#include "tnrp/RecordingNames.h"

#include <cassert>
#include <string>

int main() {
    using namespace tnrp;
    const std::string race = "f1_26_6_canadian_grand_prix_race_2026-09-24T16-31-57-729Z.tnrd";
    const std::string shootout = "f1_26_6_canadian_grand_prix_sprint_shootout_3_2026-09-24T16-25-08-454Z.tnrd";
    const std::string other = "f1_26_3_bahrain_grand_prix_qualifying_2_2026-10-10T00-53-00-000Z.tnrd";

    assert(recordingDateLabel(race) == "24 Sep");
    assert(recordingTimeLabel(race) == "16:31");
    assert(recordingDateLabel("no_stamp.tnrd").empty());
    assert(recordingDateLabel("x_2026-13-01T10-00.tnrd").empty());   // no month 13
    assert(recordingDateLabel("x_2026-03-05T10-00.tnrd") == "5 Mar");

    assert(recordingSessionLabel(race) == "Race");
    assert(recordingSessionLabel(shootout) == "Sprint Shootout");
    assert(recordingSessionLabel(other) == "Qualifying");
    assert(recordingSessionLabel("x_sprint_2026.tnrd") == "Sprint");
    assert(recordingSessionLabel("unknown.tnrd").empty());

    // Same day: the time tells them apart; different days: the date alone.
    assert(fileDateLabels(race, shootout) == std::make_pair(std::string("24 Sep 16:31"), std::string("24 Sep 16:25")));
    assert(fileDateLabels(race, other) == std::make_pair(std::string("24 Sep"), std::string("10 Oct")));
    assert(fileDateLabels(race, "").second.empty());

    assert(recordingFileLabelsJson(race, shootout) ==
           "{\"dateA\":\"24 Sep 16:31\",\"dateB\":\"24 Sep 16:25\",\"sessionA\":\"Race\",\"sessionB\":\"Sprint Shootout\"}");
    return 0;
}
