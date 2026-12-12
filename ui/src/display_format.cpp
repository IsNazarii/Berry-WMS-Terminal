#include "display_format.h"

#include "wms/display_format.h"

#include <chrono>

namespace wms::ui {

QString kilogramsText(Weight weight) { return QString::fromStdString(displayKilograms(weight)); }

QString hryvniasText(Money money) { return QString::fromStdString(displayHryvnias(money)); }

QString palletsText(int count) {
    const int lastTwo = count % 100;
    const int last = count % 10;
    const char* word = "палет";
    if (last == 1 && lastTwo != 11) {
        word = "палета";
    } else if (last >= 2 && last <= 4 && (lastTwo < 12 || lastTwo > 14)) {
        word = "палети";
    }
    return QString("%1 %2").arg(count).arg(QString::fromUtf8(word));
}

QDateTime localDateTimeOf(TimePoint at) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count();
    return QDateTime::fromMSecsSinceEpoch(ms);
}

QString timeInDay(TimePoint at, const WorkDay& day) {
    const bool inDay = at >= day.openedAt() && (!day.closedAt() || at <= *day.closedAt());
    return localDateTimeOf(at).toString(inDay ? "HH:mm" : "dd.MM HH:mm");
}

} // namespace wms::ui
