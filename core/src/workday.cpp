#include "wms/workday.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace wms {

namespace {

bool isBlank(std::string_view text) {
    return std::ranges::all_of(text, [](char c) { return c == ' ' || c == '\t' || c == '\n'; });
}

} // namespace

WorkDay::WorkDay(std::chrono::year_month_day date, TimePoint openedAt, OperatorId openedBy)
    : id_{Uuid::generateV7()}, date_{date}, openedAt_{openedAt}, openedBy_{openedBy} {
    if (!date_.ok()) throw std::invalid_argument("Work day needs a valid date");
    if (openedBy_ <= 0) throw std::invalid_argument("Work day must be opened by an operator");
}

WorkDay WorkDay::restore(WorkDayRecord record) {
    if (record.id.isNil()) throw std::invalid_argument("Restored work day needs an id");
    if (record.closedAt.has_value() != record.closedBy.has_value())
        throw std::invalid_argument("Restored work day must have both closing time and operator, or neither");
    if (record.closedAt && !record.openReceipts.empty())
        throw std::invalid_argument("Restored closed work day cannot have open receipts");

    WorkDay day{record.date, record.openedAt, record.openedBy}; // checks the date and the operator
    day.id_ = record.id;
    day.closedAt_ = record.closedAt;
    day.closedBy_ = record.closedBy;
    day.prices_ = std::move(record.prices);
    day.trucks_ = std::move(record.trucks);
    day.amendments_ = std::move(record.amendments);
    day.openReceipts_ = std::move(record.openReceipts);
    return day;
}

void WorkDay::setPrice(std::string cropCode, Money pricePerKg, TimePoint at) {
    requireOpen();
    prices_.set(std::move(cropCode), pricePerKg, at);
}

const Truck* WorkDay::findTruck(const TruckId& id) const noexcept {
    const auto found = std::ranges::find(trucks_, id, &Truck::id);
    return found != trucks_.end() ? &*found : nullptr;
}

const Truck& WorkDay::addTruck(std::string plate, int boxLimit, TruckDetails details) {
    requireOpen();
    return trucks_.emplace_back(Truck::create(std::move(plate), boxLimit, std::move(details)));
}

const Truck& WorkDay::repeatTruck(const Truck& earlier) {
    return addTruck(earlier.plate(), earlier.boxLimit(), earlier.details());
}

const Truck& WorkDay::adoptTruck(const Truck& carriedOver) {
    requireOpen();
    if (findTruck(carriedOver.id())) throw std::invalid_argument("Truck is already in this session");
    // A fresh object with the same id: it is loading again in this session.
    return trucks_.emplace_back(carriedOver.id(), carriedOver.plate(), carriedOver.boxLimit(), carriedOver.details());
}

void WorkDay::departTruck(const TruckId& id) {
    requireOpen();
    truck(id).depart();
}

void WorkDay::carryOverTruck(const TruckId& id) {
    requireOpen();
    truck(id).carryOver();
}

void WorkDay::resumeTruck(const TruckId& id) {
    requireOpen();
    truck(id).resumeLoading();
}

const OpenReceipt* WorkDay::findReceipt(const Uuid& id) const noexcept {
    const auto found = std::ranges::find(openReceipts_, id, &OpenReceipt::id);
    return found != openReceipts_.end() ? &*found : nullptr;
}

const OpenReceipt& WorkDay::openReceipt(SupplierId supplierId) {
    requireOpen();
    const auto found = std::ranges::find(openReceipts_, supplierId, &OpenReceipt::supplierId);
    if (found != openReceipts_.end()) return *found;
    return openReceipts_.emplace_back(OpenReceipt::open(supplierId, id_));
}

std::vector<std::string> WorkDay::validateChangeSupplier(
    const Uuid& receiptId, SupplierId supplierId, const std::function<std::string(SupplierId)>& supplierName) const {
    const OpenReceipt& target = receipt(receiptId);
    if (target.supplierId() == supplierId) return {"Це той самий постачальник"};
    const bool hasOwn = std::ranges::any_of(openReceipts_, [&](const OpenReceipt& r) { return r.supplierId() == supplierId; });
    if (!hasOwn) return {};
    const std::string name = supplierName ? supplierName(supplierId) : std::string{};
    // The name stays in the nominative: names are not declined automatically.
    return {name.empty() ? std::format("Постачальник #{} вже має відкритий чек: зважуйте в нього", supplierId)
                         : std::format("{} вже має відкритий чек: зважуйте в нього", name)};
}

void WorkDay::changeSupplier(const Uuid& receiptId, SupplierId supplierId) {
    requireOpen();
    if (!validateChangeSupplier(receiptId, supplierId).empty())
        throw std::logic_error("Receipt cannot change its supplier");
    receipt(receiptId)->changeSupplier(supplierId);
}

std::vector<std::string> WorkDay::validateDiscardReceipt(const Uuid& receiptId) const {
    const auto& lines = receipt(receiptId).weighings();
    if (std::ranges::any_of(lines, [](const Weighing& w) { return !w.cancelled; }))
        return {"У чеку є палети: анулюйте їх або змініть постачальника чека"};
    return {};
}

void WorkDay::discardReceipt(const Uuid& receiptId) {
    requireOpen();
    if (!validateDiscardReceipt(receiptId).empty()) throw std::logic_error("Receipt still has pallets");
    openReceipts_.erase(receipt(receiptId));
}

std::size_t WorkDay::addWeighing(const Uuid& receiptId, Weighing weighing, TimePoint at) {
    const auto target = receipt(receiptId);
    if (weighing.priceSource == PriceSource::DayPrice) {
        weighing.pricePerKg = prices_.priceAt(weighing.cropCode, at).value_or(Money{});
    }
    return target->add(std::move(weighing));
}

std::vector<std::string> WorkDay::validateCancel(const Uuid& receiptId, std::size_t index,
                                                 const Journal& journal) const {
    const OpenReceipt& open = receipt(receiptId);
    std::vector<std::string> errors = journal.validateCancel(open, index);
    if (!errors.empty()) return errors;
    for (const Allocation* part : journal.allocationsOf(receiptId, index)) {
        if (accepts(part->destination())) continue;
        const Truck* gone = findTruck(std::get<TruckId>(part->destination()));
        errors.push_back(std::format("Палета вже у вантажівці {}, яка не завантажується", gone ? gone->plate() : "?"));
    }
    return errors;
}

std::vector<AllocationReversal> WorkDay::cancelWeighing(const Uuid& receiptId, std::size_t index,
                                                        const Journal& journal, std::optional<OperatorId> by) {
    if (!validateCancel(receiptId, index, journal).empty()) throw std::logic_error("Weighing cannot be cancelled");
    receipt(receiptId)->cancel(index);
    return journal.reversalsOf(receiptId, index, by);
}

namespace {

// Where the loading record put its berries; nullopt when the journal has no such record.
std::optional<Destination> placeOf(const Uuid& recordId, const Journal& journal) {
    if (const Allocation* a = journal.findAllocation(recordId)) return a->destination();
    if (const StockShipment* s = journal.findShipment(recordId)) return Destination{s->truckId()};
    return std::nullopt;
}

// The same berries as the record (crop, receipt and pallet number), with
// another cargo and place. The record must exist; a shipment goes to a truck.
std::variant<Allocation, StockShipment> reloaded(const Uuid& recordId, const Cargo& cargo, const Destination& to,
                                                 const Journal& journal, std::optional<OperatorId> by) {
    if (const Allocation* a = journal.findAllocation(recordId)) {
        return Allocation{Uuid::generateV7(), Clock::now(),       a->receiptId(), to, a->cropCode(),
                          cargo,              a->weighingIndex(), SyncStatus::Pending, by};
    }
    const StockShipment& s = *journal.findShipment(recordId);
    return StockShipment::create(s.cropCode(), cargo, std::get<TruckId>(to), by);
}

Cargo cargoOfRecord(const Uuid& recordId, const Journal& journal) {
    if (const Allocation* a = journal.findAllocation(recordId)) return a->cargo();
    return journal.findShipment(recordId)->cargo();
}

} // namespace

std::optional<std::string> WorkDay::whyNotReloading(const Destination& place) const {
    const auto* truckId = std::get_if<TruckId>(&place);
    if (truckId == nullptr) return std::nullopt;
    const Truck* truck = findTruck(*truckId);
    if (truck == nullptr) return "Вантажівка не з цієї сесії";
    if (!truck->acceptsCargo()) return std::format("Вантажівка {} вже не завантажується", truck->plate());
    return std::nullopt;
}

std::vector<std::string> WorkDay::validateTakeOff(const Uuid& recordId, const Journal& journal) const {
    const auto place = placeOf(recordId, journal);
    if (!place) return {"Запис вантаження не знайдено в журналі"};
    // A probe: the journal checks the record is in force and the stock allows it.
    std::vector<std::string> errors = journal.validateReversal(AllocationReversal{Uuid::generateV7(), Clock::now(), recordId});
    if (!errors.empty()) return errors;
    if (auto why = whyNotReloading(*place)) errors.push_back(std::move(*why));
    return errors;
}

AllocationReversal WorkDay::takeOff(const Uuid& recordId, const Journal& journal, std::optional<OperatorId> by,
                                    std::string_view reason) const {
    if (!validateTakeOff(recordId, journal).empty()) throw std::logic_error("Loading record cannot be taken off");
    return AllocationReversal{Uuid::generateV7(), Clock::now(), recordId, SyncStatus::Pending, by, reason};
}

std::optional<std::string> WorkDay::whyNotMovedTo(const Uuid& recordId, const Destination& to,
                                                  const Journal& journal) const {
    if (journal.findShipment(recordId) != nullptr && std::holds_alternative<ToWarehouse>(to)) {
        return "Зі складу — лише у вантажівку; щоб повернути ящики на склад, зніміть їх";
    }
    if (placeOf(recordId, journal) == to) return "Це те саме місце";
    return whyNotReloading(to);
}

std::vector<std::string> WorkDay::validateMove(const Uuid& recordId, const Destination& to,
                                               const Journal& journal) const {
    std::vector<std::string> errors = validateTakeOff(recordId, journal);
    if (!errors.empty()) return errors;
    if (auto why = whyNotMovedTo(recordId, to, journal)) errors.push_back(std::move(*why));
    return errors;
}

WorkDay::Move WorkDay::move(const Uuid& recordId, const Destination& to, const Journal& journal,
                            std::optional<OperatorId> by, std::string_view reason) const {
    if (!validateMove(recordId, to, journal).empty()) throw std::logic_error("Loading record cannot be moved");
    // Same cargo and pallet number: the berries are the same, only the place changes.
    return {AllocationReversal{Uuid::generateV7(), Clock::now(), recordId, SyncStatus::Pending, by, reason},
            reloaded(recordId, cargoOfRecord(recordId, journal), to, journal, by)};
}

std::vector<std::string> WorkDay::validateSplit(const Uuid& recordId, const PartOnScale& part,
                                                const std::optional<Destination>& to, const Journal& journal) const {
    std::vector<std::string> errors = validateTakeOff(recordId, journal);
    if (!errors.empty()) return errors;
    const Cargo whole = cargoOfRecord(recordId, journal);
    if (part.boxes <= 0) {
        errors.emplace_back("Вкажіть, скільки ящиків знято на ваги");
    } else if (part.boxes > whole.boxes) {
        errors.push_back(std::format("У записі лише {} ящ.", whole.boxes));
    } else if (part.boxes == whole.boxes) {
        errors.push_back(std::format("Це всі {} ящ.: перемістіть або зніміть увесь запис", whole.boxes));
    } else if (!part.net().isPositive()) {
        errors.emplace_back("Вага частини має бути більшою за нуль: перевірте показ ваг і тару");
    } else if (part.net() >= whole.weight) {
        // The rest would weigh nothing: the reading or the tare is wrong.
        errors.push_back(std::format("{} ящ. не можуть важити {}: увесь запис — {} ящ., {}", part.boxes,
                                     formatWeight(part.net()), whole.boxes, formatWeight(whole.weight)));
    }
    if (to) {
        if (auto why = whyNotMovedTo(recordId, *to, journal)) errors.push_back(std::move(*why));
    }
    return errors;
}

WorkDay::Split WorkDay::split(const Uuid& recordId, const PartOnScale& part, const std::optional<Destination>& to,
                              const Journal& journal, std::optional<OperatorId> by, std::string_view reason) const {
    if (!validateSplit(recordId, part, to, journal).empty()) throw std::logic_error("Loading record cannot be split");
    const Cargo whole = cargoOfRecord(recordId, journal);
    const Cargo weighed{.boxes = part.boxes, .weight = part.net()};
    // The rest is the difference, not a second weighing: the parts add up to
    // what the receipt says, and drying out is not counted (рішення 12.12).
    const Cargo rest{.boxes = whole.boxes - weighed.boxes, .weight = whole.weight - weighed.weight};
    Split result{AllocationReversal{Uuid::generateV7(), Clock::now(), recordId, SyncStatus::Pending, by, reason},
                 reloaded(recordId, rest, *placeOf(recordId, journal), journal, by), std::nullopt};
    if (to) result.part = reloaded(recordId, weighed, *to, journal, by);
    return result;
}

std::optional<Destination> WorkDay::nextDestination(const Uuid& receiptId, std::string_view cropCode,
                                                    std::optional<Destination> target,
                                                    const Journal& journal) const {
    const std::vector<Weighing>& lines = receipt(receiptId).weighings();
    for (std::size_t i = lines.size(); i-- > 0;) {
        if (lines[i].cropCode != cropCode) continue;
        // Cancelled pallets have no allocation: a mistake does not lead.
        const auto went = journal.destinationOf(receiptId, i);
        if (went && accepts(*went)) return went;
        if (went) break; // its truck left: the crop starts over at the target
    }
    if (target && accepts(*target)) return target;
    return std::nullopt;
}

std::optional<Allocation> WorkDay::autoAllocation(const Uuid& receiptId, std::size_t index,
                                                  std::optional<Destination> target, const Journal& journal,
                                                  std::optional<OperatorId> by) const {
    const OpenReceipt& open = receipt(receiptId);
    const Weighing& pallet = open.weighings().at(index);
    if (pallet.cancelled || !journal.allocationsOf(receiptId, index).empty()) return std::nullopt;

    const auto destination = nextDestination(receiptId, pallet.cropCode, target, journal);
    if (!destination) return std::nullopt;
    if (const auto* truckId = std::get_if<TruckId>(&*destination)) {
        if (findTruck(*truckId)->boxesLeft(journal.loadOf(*truckId)) < pallet.boxCount) return std::nullopt;
    }
    return Allocation::wholeWeighing(open, index, *destination, by);
}

Receipt WorkDay::closeReceipt(const Uuid& receiptId, Settlement settlement) {
    const auto target = receipt(receiptId);
    Receipt closed = target->close(settlement);
    openReceipts_.erase(target);
    return closed;
}

std::vector<std::string> WorkDay::validatePay(const Uuid& receiptId, const std::vector<CropPrice>& prices,
                                              TimePoint at) const {
    const OpenReceipt copy = priced(receiptId, prices, at);
    std::vector<std::string> errors;
    for (const std::string& crop : copy.crops()) {
        const auto price = std::ranges::find(prices, crop, &CropPrice::cropCode);
        if (price == prices.end() || !price->pricePerKg.isPositive()) {
            errors.push_back(std::format("Ціна за кг для {} має бути більшою за нуль", crop));
        }
    }
    // The per-line price errors would only repeat the ones above.
    if (errors.empty()) errors = copy.validateClose(Settlement::OnSite);
    return errors;
}

PaidReceipt WorkDay::payReceipt(const Uuid& receiptId, const std::vector<CropPrice>& prices, PaymentMethod method,
                                OperatorId paidBy, TimePoint at) {
    if (!validatePay(receiptId, prices, at).empty()) throw std::logic_error("Receipt cannot be paid yet");
    Receipt closed = priced(receiptId, prices, at).close(Settlement::OnSite);
    Payment payment{Uuid::generateV7(), at, closed.supplierId(), closed.amount(), method, paidBy, SyncStatus::Pending,
                    id_, closed.id()};
    openReceipts_.erase(receipt(receiptId));
    return {.receipt = std::move(closed), .payment = std::move(payment)};
}

std::vector<std::string> WorkDay::validateClose(const std::function<std::string(SupplierId)>& supplierName) const {
    std::vector<std::string> errors;
    for (const OpenReceipt& r : openReceipts_) {
        const std::string name = supplierName ? supplierName(r.supplierId()) : std::string{};
        errors.push_back(name.empty()
                             ? std::format("Чек постачальника #{} ще відкритий: закрийте його", r.supplierId())
                             : std::format("Чек {} ще відкритий: закрийте його", name));
    }
    for (const Truck& t : trucks_) {
        if (t.status() == TruckStatus::Loading) {
            errors.push_back(std::format("Вантажівка {} ще завантажується: закрийте її або перенесіть у наступну сесію",
                                         t.plate()));
        }
    }
    return errors;
}

void WorkDay::close(TimePoint at, OperatorId by) {
    requireOpen();
    if (by <= 0) throw std::invalid_argument("Work day must be closed by an operator");
    if (!validateClose().empty()) throw std::logic_error("Session cannot be closed yet: see validateClose()");
    closedAt_ = at;
    closedBy_ = by;
}

template <class Change>
void WorkDay::amend(const Amendment& amendment, std::string description, Change change) {
    if (amendment.by <= 0) throw std::invalid_argument("Amendment needs an operator");
    if (isBlank(amendment.reason)) throw std::invalid_argument("Amendment needs a reason");
    // Apply first: if the change throws, nothing is logged.
    change();
    amendments_.push_back({amendment, std::move(description)});
}

void WorkDay::setPrice(std::string cropCode, Money pricePerKg, TimePoint at, const Amendment& amendment) {
    auto description = std::format("Ціна {}: {}", cropCode, formatMoney(pricePerKg));
    amend(amendment, std::move(description), [&] { prices_.set(std::move(cropCode), pricePerKg, at); });
}

const Truck& WorkDay::addTruck(std::string plate, int boxLimit, const Amendment& amendment, TruckDetails details) {
    auto description = std::format("Додано вантажівку {}", plate);
    const Truck* added = nullptr;
    amend(amendment, std::move(description),
          [&] { added = &trucks_.emplace_back(Truck::create(std::move(plate), boxLimit, std::move(details))); });
    return *added;
}

void WorkDay::departTruck(const TruckId& id, const Amendment& amendment) {
    Truck& t = truck(id);
    amend(amendment, std::format("Вантажівку {} відправлено", t.plate()), [&] { t.depart(); });
}

void WorkDay::carryOverTruck(const TruckId& id, const Amendment& amendment) {
    Truck& t = truck(id);
    amend(amendment, std::format("Вантажівку {} перенесено в наступну сесію", t.plate()), [&] { t.carryOver(); });
}

std::vector<Truck> WorkDay::trucksForNextSession() const {
    std::vector<Truck> result;
    std::ranges::copy_if(trucks_, std::back_inserter(result),
                         [](const Truck& t) { return t.status() == TruckStatus::CarriedOver; });
    return result;
}

std::vector<OpenReceipt>::iterator WorkDay::receipt(const Uuid& id) {
    const auto found = std::ranges::find(openReceipts_, id, &OpenReceipt::id);
    if (found == openReceipts_.end()) throw std::invalid_argument("Receipt is not open in this session");
    return found;
}

const OpenReceipt& WorkDay::receipt(const Uuid& id) const {
    const OpenReceipt* found = findReceipt(id);
    if (found == nullptr) throw std::invalid_argument("Receipt is not open in this session");
    return *found;
}

OpenReceipt WorkDay::priced(const Uuid& receiptId, const std::vector<CropPrice>& prices, TimePoint at) const {
    OpenReceipt copy = receipt(receiptId);
    for (const CropPrice& p : prices) {
        const bool dayPrice = prices_.priceAt(p.cropCode, at) == p.pricePerKg;
        copy.setPrice(p.cropCode, p.pricePerKg, dayPrice ? PriceSource::DayPrice : PriceSource::Manual);
    }
    return copy;
}

bool WorkDay::accepts(const Destination& destination) const noexcept {
    const auto* truckId = std::get_if<TruckId>(&destination);
    if (truckId == nullptr) return true;
    const Truck* found = findTruck(*truckId);
    return found != nullptr && found->acceptsCargo();
}

void WorkDay::requireOpen() const {
    if (!isOpen()) throw std::logic_error("Work day is already closed");
}

Truck& WorkDay::truck(const TruckId& id) {
    const auto found = std::ranges::find(trucks_, id, &Truck::id);
    if (found == trucks_.end()) throw std::invalid_argument("Truck is not in this session");
    return *found;
}

bool WorkDay::mentionsCrop(std::string_view cropCode) const noexcept {
    return std::ranges::any_of(openReceipts_, [cropCode](const OpenReceipt& r) {
        return std::ranges::any_of(r.weighings(), [cropCode](const Weighing& w) { return w.cropCode == cropCode; });
    });
}

} // namespace wms
