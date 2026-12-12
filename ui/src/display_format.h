#pragma once

#include "wms/quantity.h"
#include "wms/transaction.h"
#include "wms/workday.h"

#include <QDateTime>
#include <QString>

namespace wms::ui {

// The core's displayKilograms/displayHryvnias as QStrings for the screens.
[[nodiscard]] QString kilogramsText(Weight weight);
[[nodiscard]] QString hryvniasText(Money money);
// "1 палета", "3 палети", "5 палет": Ukrainian plural by the last digits.
[[nodiscard]] QString palletsText(int count);
[[nodiscard]] QDateTime localDateTimeOf(TimePoint at);
// A record's time within a work day: only the time; one from outside the day
// (yesterday's pallet in a carried-over truck) gets its date too, so it does not pass for today's.
[[nodiscard]] QString timeInDay(TimePoint at, const WorkDay& day);

} // namespace wms::ui
