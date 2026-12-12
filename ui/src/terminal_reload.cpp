// The allocation screen's reloading part of Terminal (рішення 12.12): what lies
// in a loading truck is moved, split on the scale or taken off. WorkDay decides;
// this finds the records, reads the scale and stores the result in one transaction.
// Kept apart from terminal.cpp only to keep that file readable; same class.
#include "terminal.h"

#include "display_format.h"

#include <variant>

namespace wms::ui {

namespace {

// As terminal.cpp's joined(): one message per line.
QString joinedErrors(const std::vector<std::string>& errors) {
    QStringList lines;
    for (const auto& e : errors) lines << QString::fromStdString(e);
    return lines.join("\n");
}

} // namespace

QString Terminal::reloadTruckId() const {
    if (!workDay_ || !reloadTruckId_) return {};
    const Truck* truck = workDay_->findTruck(*reloadTruckId_);
    // A truck sent off meanwhile has nothing left to reload: the receipt view comes back.
    if (!truck || !truck->acceptsCargo()) return {};
    return QString::fromStdString(reloadTruckId_->toString());
}

QVariantList Terminal::reloadRecords() const {
    QVariantList list;
    if (reloadTruckId().isEmpty()) return list;
    // The truck's whole trip: a carried-over one shows yesterday's pallets too, they can be reloaded as well.
    const LoadingHistory history{*workDay_, journal_, workDay_->openReceipts()};
    for (const LoadingEntry& e : history.intoTruck(*reloadTruckId_)) {
        if (e.reversed()) continue;
        // The pallet's own box tare is what is on the scale again; boxes from the warehouse get the default.
        QString tare = defaultBoxTare_;
        if (e.receiptId && e.weighingIndex) {
            const OpenReceipt* open = workDay_->findReceipt(*e.receiptId);
            const Receipt* closed = journal_.findReceipt(*e.receiptId);
            const std::vector<Weighing>* lines = open ? &open->weighings() : closed ? &closed->weighings() : nullptr;
            if (lines && *e.weighingIndex < lines->size()) tare = kilogramsText((*lines)[*e.weighingIndex].tarePerBox);
        }
        list.append(QVariantMap{
            {"recordId", QString::fromStdString(e.recordId.toString())},
            {"time", timeInDay(e.at, *workDay_)},
            {"from", e.fromWarehouse() ? tr("зі складу")
                     : e.supplierId    ? supplierNameOf(*e.supplierId)
                                       : tr("(чек невідомий)")},
            {"crop", cropName(e.cropCode)},
            {"pallet", e.weighingIndex ? QString::number(*e.weighingIndex + 1) : QString("—")},
            {"boxes", e.cargo.boxes},
            {"kg", kilogramsText(e.cargo.weight)},
            {"by", e.by ? operatorNameOf(*e.by) : QString("—")},
            {"fromWarehouse", e.fromWarehouse()},
            {"tare", tare},
        });
    }
    return list;
}

void Terminal::showTruckContents(const QString& truckId) {
    const auto id = Uuid::parse(truckId.toStdString());
    reloadTruckId_ = id && workDay_ && workDay_->findTruck(*id) ? id : std::nullopt;
    emit allocationChanged();
}

QString Terminal::moveRecord(const QString& recordId, const QString& destinationId, const QString& reason) {
    const auto id = Uuid::parse(recordId.toStdString());
    if (!workDay_ || !id) return tr("Запис не знайдено");
    const auto destination = destinationFor(destinationId);
    if (const auto* error = std::get_if<QString>(&destination)) return *error;
    const auto& to = std::get<Destination>(destination);

    if (const auto errors = workDay_->validateMove(*id, to, journal_); !errors.empty()) return joinedErrors(errors);
    const WorkDay::Move move = workDay_->move(*id, to, journal_, currentOperatorId_, reason.toStdString());
    recordReload(move.takenOff, {move.loaded});
    return {};
}

QString Terminal::takeOffRecord(const QString& recordId, const QString& reason) {
    const auto id = Uuid::parse(recordId.toStdString());
    if (!workDay_ || !id) return tr("Запис не знайдено");
    if (const auto errors = workDay_->validateTakeOff(*id, journal_); !errors.empty()) return joinedErrors(errors);
    recordReload(workDay_->takeOff(*id, journal_, currentOperatorId_, reason.toStdString()), {});
    return {};
}

std::variant<WorkDay::PartOnScale, QString> Terminal::partOnScale(const QString& boxesText,
                                                                 const QString& tarePerBox) const {
    bool ok = false;
    const int boxes = boxesText.trimmed().toInt(&ok);
    if (!ok || boxes <= 0) return tr("Скільки ящиків на вагах — ціле додатне число");
    const auto tare = parseWeight(tarePerBox.toStdString());
    if (!tare || tare->isNegative()) return tr("Тара ящика — кілограми, напр. 1,2 або 0,35");
    // Only the scale (рішення 12.12): no typed weight and no share of the record by boxes.
    const auto gross = scaleMonitor_.stableWeight();
    if (!gross) return tr("Чекаємо стабільної ваги");
    return WorkDay::PartOnScale{.boxes = boxes, .gross = *gross, .tarePerBox = *tare};
}

QVariantMap Terminal::splitPreview(const QString& recordId, const QString& boxes, const QString& tarePerBox) const {
    const auto id = Uuid::parse(recordId.toStdString());
    if (!workDay_ || !id) return {{"ok", false}, {"text", tr("Запис не знайдено")}};
    const auto part = partOnScale(boxes, tarePerBox);
    if (const auto* error = std::get_if<QString>(&part)) return {{"ok", false}, {"text", *error}};
    const auto& weighed = std::get<WorkDay::PartOnScale>(part);
    // Without a place: the operator may not have chosen it yet; splitRecord checks it.
    if (const auto errors = workDay_->validateSplit(*id, weighed, std::nullopt, journal_); !errors.empty())
        return {{"ok", false}, {"text", joinedErrors(errors)}};

    const Cargo whole = [&] {
        if (const Allocation* a = journal_.findAllocation(*id)) return a->cargo();
        return journal_.findShipment(*id)->cargo();
    }();
    return {{"ok", true},
            {"text", tr("нетто частини %1 кг · лишиться %2 ящ., %3 кг")
                         .arg(kilogramsText(weighed.net()))
                         .arg(whole.boxes - weighed.boxes)
                         .arg(kilogramsText(whole.weight - weighed.net()))}};
}

QString Terminal::splitRecord(const QString& recordId, const QString& boxes, const QString& tarePerBox,
                              const QString& destinationId, const QString& reason) {
    const auto id = Uuid::parse(recordId.toStdString());
    if (!workDay_ || !id) return tr("Запис не знайдено");
    const auto part = partOnScale(boxes, tarePerBox);
    if (const auto* error = std::get_if<QString>(&part)) return *error;
    std::optional<Destination> to;
    if (!destinationId.isEmpty()) {
        const auto destination = destinationFor(destinationId);
        if (const auto* error = std::get_if<QString>(&destination)) return *error;
        to = std::get<Destination>(destination);
    }
    const auto& weighed = std::get<WorkDay::PartOnScale>(part);
    if (const auto errors = workDay_->validateSplit(*id, weighed, to, journal_); !errors.empty())
        return joinedErrors(errors);

    WorkDay::Split split = workDay_->split(*id, weighed, to, journal_, currentOperatorId_, reason.toStdString());
    // The rest first: then each record passes the journal's pallet checks on its own (see WorkDay::split).
    std::vector<std::variant<Allocation, StockShipment>> loaded{std::move(split.rest)};
    if (split.part) loaded.push_back(std::move(*split.part));
    recordReload(split.takenOff, loaded);
    return {};
}

void Terminal::recordReload(const AllocationReversal& takenOff,
                            const std::vector<std::variant<Allocation, StockShipment>>& loaded) {
    {
        // Taken off and loaded again together, or neither after a crash: berries never vanish or double.
        sqlite::ScopedTransaction transaction{db_};
        journalStore_.save(takenOff);
        for (const auto& r : loaded) std::visit([&](const auto& record) { journalStore_.save(record); }, r);
        transaction.commit();
    }
    journal_.add(takenOff);
    for (const auto& r : loaded) std::visit([&](const auto& record) { journal_.add(record); }, r);
    emit journalChanged();
}

} // namespace wms::ui
