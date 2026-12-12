#include "wms/journal.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>
#include <variant>

namespace wms {

bool Journal::registerId(const Uuid& id) { return ids_.insert(id).second; }

bool Journal::add(Receipt receipt) {
    if (!registerId(receipt.id())) return false;
    receipts_.push_back(std::move(receipt));
    return true;
}

bool Journal::add(Payment payment) {
    if (!registerId(payment.id())) return false;
    payments_.push_back(std::move(payment));
    return true;
}

bool Journal::add(Allocation allocation) {
    if (!registerId(allocation.id())) return false;
    allocations_.push_back(std::move(allocation));
    return true;
}

bool Journal::add(AllocationReversal reversal) {
    if (!registerId(reversal.id())) return false;
    reversed_.insert(reversal.allocationId());
    reversals_.push_back(std::move(reversal));
    return true;
}

bool Journal::add(StockShipment shipment) {
    if (!registerId(shipment.id())) return false;
    shipments_.push_back(std::move(shipment));
    return true;
}

Money Journal::balanceOf(SupplierId supplierId) const noexcept {
    // balanceEffect() is virtual: each record type knows its own sign.
    Money balance;
    for (const auto& r : receipts_) {
        if (r.supplierId() == supplierId) balance += r.balanceEffect();
    }
    for (const auto& p : payments_) {
        if (p.supplierId() == supplierId) balance += p.balanceEffect();
    }
    return balance;
}

std::vector<const Transaction*> Journal::historyOf(SupplierId supplierId) const {
    std::vector<const Transaction*> history;
    for (const auto& r : receipts_) {
        if (r.supplierId() == supplierId) history.push_back(&r);
    }
    for (const auto& p : payments_) {
        if (p.supplierId() == supplierId) history.push_back(&p);
    }
    // Stable: records made in the same instant keep receipts before payments.
    std::ranges::stable_sort(history, {}, &Transaction::createdAt);
    return history;
}

std::vector<const Receipt*> Journal::receiptsOf(const Uuid& sessionId) const {
    std::vector<const Receipt*> found;
    for (const auto& r : receipts_) {
        if (r.sessionId() == sessionId) found.push_back(&r);
    }
    return found;
}

std::vector<const Payment*> Journal::paymentsOf(const Uuid& sessionId) const {
    std::vector<const Payment*> found;
    for (const auto& p : payments_) {
        if (p.sessionId() == sessionId) found.push_back(&p);
    }
    return found;
}

Placement Journal::placementOf(const Uuid& receiptId) const noexcept {
    Placement placement;
    for (const auto& a : activeAllocations()) {
        if (a.receiptId() != receiptId) continue;
        if (std::holds_alternative<ToWarehouse>(a.destination())) {
            placement.inWarehouse += a.cargo();
        } else {
            placement.inTrucks += a.cargo();
        }
    }
    return placement;
}

Cargo Journal::loadOf(const TruckId& truckId) const noexcept {
    Cargo load;
    for (const auto& a : activeAllocations()) {
        if (a.destination() == Destination{truckId}) load += a.cargo();
    }
    for (const auto& s : activeShipments()) {
        if (s.truckId() == truckId) load += s.cargo();
    }
    return load;
}

Cargo Journal::stockOf(std::string_view cropCode) const noexcept {
    Cargo stock;
    for (const auto& a : activeAllocations()) {
        if (std::holds_alternative<ToWarehouse>(a.destination()) && a.cropCode() == cropCode) stock += a.cargo();
    }
    for (const auto& s : activeShipments()) {
        if (s.cropCode() == cropCode) stock -= s.cargo();
    }
    return stock;
}

bool Journal::mentionsCrop(std::string_view cropCode) const noexcept {
    // Allocations and shipments come from receipts, but a sync may bring them first.
    const auto inReceipt = [cropCode](const Receipt& r) {
        return std::ranges::any_of(r.weighings(), [cropCode](const Weighing& w) { return w.cropCode == cropCode; });
    };
    return std::ranges::any_of(receipts_, inReceipt) ||
           std::ranges::any_of(allocations_, [cropCode](const Allocation& a) { return a.cropCode() == cropCode; }) ||
           std::ranges::any_of(shipments_, [cropCode](const StockShipment& s) { return s.cropCode() == cropCode; });
}

const Receipt* Journal::findReceipt(const Uuid& id) const noexcept {
    for (const auto& r : receipts_) {
        if (r.id() == id) return &r;
    }
    return nullptr;
}

const AllocationReversal* Journal::reversalFor(const Uuid& recordId) const noexcept {
    const auto found = std::ranges::find(reversals_, recordId, &AllocationReversal::allocationId);
    return found == reversals_.end() ? nullptr : &*found;
}

const Allocation* Journal::findAllocation(const Uuid& id) const noexcept {
    const auto found = std::ranges::find(allocations_, id, &Allocation::id);
    return found == allocations_.end() ? nullptr : &*found;
}

const StockShipment* Journal::findShipment(const Uuid& id) const noexcept {
    const auto found = std::ranges::find(shipments_, id, &StockShipment::id);
    return found == shipments_.end() ? nullptr : &*found;
}

const Payment* Journal::paymentFor(const Uuid& receiptId) const noexcept {
    for (const auto& p : payments_) {
        if (p.receiptId() == receiptId) return &p;
    }
    return nullptr;
}

Cargo Journal::unallocatedOf(const Uuid& receiptId, std::string_view cropCode) const {
    const Receipt* receipt = findReceipt(receiptId);
    if (receipt == nullptr) throw std::invalid_argument("Receipt is not in the journal");
    Cargo left = receipt->cargoOf(cropCode);
    left -= allocatedOf(receiptId, cropCode);
    return left;
}

Cargo Journal::unallocatedOf(const OpenReceipt& receipt, std::string_view cropCode) const noexcept {
    Cargo left = receipt.cargoOf(cropCode);
    left -= allocatedOf(receipt.id(), cropCode);
    return left;
}

Cargo Journal::allocatedOf(const Uuid& receiptId, std::string_view cropCode) const noexcept {
    Cargo taken;
    for (const auto& a : activeAllocations()) {
        if (a.receiptId() == receiptId && a.cropCode() == cropCode) taken += a.cargo();
    }
    return taken;
}

Cargo Journal::allocatedOf(const Uuid& receiptId, std::size_t weighingIndex) const noexcept {
    Cargo taken;
    for (const auto& a : activeAllocations()) {
        if (a.receiptId() == receiptId && a.weighingIndex() == weighingIndex) taken += a.cargo();
    }
    return taken;
}

std::optional<Destination> Journal::destinationOf(const Uuid& receiptId, std::size_t weighingIndex) const noexcept {
    std::optional<Destination> latest;
    for (const auto& a : activeAllocations()) {
        if (a.receiptId() == receiptId && a.weighingIndex() == weighingIndex) latest = a.destination();
    }
    return latest;
}

std::vector<const Allocation*> Journal::allocationsOf(const Uuid& receiptId, std::size_t weighingIndex) const {
    std::vector<const Allocation*> found;
    for (const auto& a : activeAllocations()) {
        if (a.receiptId() == receiptId && a.weighingIndex() == weighingIndex) found.push_back(&a);
    }
    return found;
}

Cargo Journal::leftOnPallet(const Receipt& receipt, std::size_t weighingIndex) const {
    const Weighing& weighing = receipt.weighings().at(weighingIndex);
    if (weighing.cancelled) return {};
    Cargo left = weighing.cargo();
    left -= allocatedOf(receipt.id(), weighingIndex);
    return left;
}

Cargo Journal::leftOnPallet(const OpenReceipt& receipt, std::size_t weighingIndex) const {
    const Weighing& weighing = receipt.weighings().at(weighingIndex);
    if (weighing.cancelled) return {};
    Cargo left = weighing.cargo();
    left -= allocatedOf(receipt.id(), weighingIndex);
    return left;
}

std::vector<const Receipt*> Journal::waitingForAllocation() const {
    std::vector<const Receipt*> waiting;
    for (const auto& r : receipts_) {
        // Box counts decide, as in checkAllocation(): weight may differ by rounding.
        const bool anyLeft = std::ranges::any_of(r.weighings(), [&](const Weighing& w) {
            return !w.cancelled && unallocatedOf(r.id(), w.cropCode).boxes > 0;
        });
        if (anyLeft) waiting.push_back(&r);
    }
    return waiting;
}

Allocation Journal::boxesOf(const Uuid& receiptId, std::string_view cropCode, int boxes, Destination destination,
                            std::optional<OperatorId> by) const {
    const Receipt* receipt = findReceipt(receiptId);
    if (receipt == nullptr) throw std::invalid_argument("Receipt is not in the journal");
    return Allocation::boxesOf(*receipt, cropCode, boxes, destination, unallocatedOf(receiptId, cropCode), by);
}

Allocation Journal::boxesOf(const OpenReceipt& receipt, std::string_view cropCode, int boxes, Destination destination,
                            std::optional<OperatorId> by) const {
    return Allocation::boxesOf(receipt, cropCode, boxes, destination, unallocatedOf(receipt, cropCode), by);
}

std::vector<std::string> Journal::validateAllocation(const Allocation& allocation) const {
    const Receipt* receipt = findReceipt(allocation.receiptId());
    if (receipt == nullptr) {
        std::vector<std::string> errors = allocation.validate();
        errors.emplace_back("Чек не знайдено в журналі");
        return errors;
    }
    return checkAllocation(allocation, *receipt);
}

std::vector<std::string> Journal::validateAllocation(const Allocation& allocation,
                                                     const OpenReceipt& receipt) const {
    if (allocation.receiptId() != receipt.id()) throw std::invalid_argument("Allocation is from another receipt");
    return checkAllocation(allocation, receipt);
}

std::vector<std::string> Journal::validateCancel(const OpenReceipt& receipt, std::size_t index) const {
    const Weighing& weighing = receipt.weighings().at(index);
    if (weighing.cancelled) return {std::format("Зважування {} вже анульовано", index + 1)};

    // The pallet's own allocations go back with it, every part of it.
    int allocated = allocatedOf(receipt.id(), weighing.cropCode).boxes;
    for (const Allocation* own : allocationsOf(receipt.id(), index)) {
        if (auto errors = validateReversal(AllocationReversal::of(*own)); !errors.empty()) return errors;
        allocated -= own->cargo().boxes;
    }
    // Allocations by box count are not tied to a pallet: whatever is left of
    // the crop after cancelling must still cover them.
    const int left = receipt.cargoOf(weighing.cropCode).boxes - weighing.boxCount;
    if (left < allocated) {
        return {std::format("Без зважування {} лишиться {} ящ. культури {}, а розподілено вже {}", index + 1, left,
                            weighing.cropCode, allocated)};
    }
    return {};
}

std::vector<AllocationReversal> Journal::reversalsOf(const Uuid& receiptId, std::size_t weighingIndex,
                                                     std::optional<OperatorId> by) const {
    std::vector<AllocationReversal> reversals;
    for (const Allocation* a : allocationsOf(receiptId, weighingIndex)) reversals.push_back(AllocationReversal::of(*a, by));
    return reversals;
}

// Defined here and only used here, so the header does not need it.
template <WeighedReceipt R>
std::vector<std::string> Journal::checkAllocation(const Allocation& allocation, const R& receipt) const {
    std::vector<std::string> errors = allocation.validate();
    if (const auto index = allocation.weighingIndex()) {
        const Weighing& weighing = receipt.weighings().at(*index);
        if (weighing.cancelled) errors.push_back(std::format("Зважування {} анульовано", *index + 1));

        // A pallet goes whole or in measured parts. The parts must add up to
        // the pallet exactly: the last one takes what is left to the gram, any
        // other leaves some weight for the boxes still on it.
        Cargo onPallet = weighing.cargo();
        onPallet -= allocatedOf(allocation.receiptId(), *index);
        const Cargo& part = allocation.cargo();
        if (onPallet.boxes <= 0) {
            errors.push_back(std::format("Зважування {} вже розподілено", *index + 1));
        } else if (part.boxes > onPallet.boxes) {
            errors.push_back(std::format("На палеті {} лишилось лише {} ящ.", *index + 1, onPallet.boxes));
        } else if (part.boxes == onPallet.boxes && part.weight != onPallet.weight) {
            errors.push_back(std::format("Решта палети {} важить {}, а не {}", *index + 1,
                                         formatWeight(onPallet.weight), formatWeight(part.weight)));
        } else if (part.boxes < onPallet.boxes && part.weight >= onPallet.weight) {
            errors.push_back(std::format("{} ящ. не можуть важити {}: на палеті {} лишилось {} разом з рештою ящиків",
                                         part.boxes, formatWeight(part.weight), *index + 1,
                                         formatWeight(onPallet.weight)));
        }
    }

    // Boxes are what the operator counts; the weight follows from them, so a
    // separate weight check would only report rounding noise.
    Cargo left = receipt.cargoOf(allocation.cropCode());
    left -= allocatedOf(allocation.receiptId(), allocation.cropCode());
    if (allocation.cargo().boxes > left.boxes) {
        errors.push_back(std::format("Залишилось лише {} ящ. культури {}", left.boxes, allocation.cropCode()));
    }
    return errors;
}

std::vector<std::string> Journal::validateReversal(const AllocationReversal& reversal) const {
    std::vector<std::string> errors = reversal.validate();
    const Allocation* allocation = findAllocation(reversal.allocationId());
    if (allocation == nullptr && findShipment(reversal.allocationId()) == nullptr) {
        errors.emplace_back("Запис вантаження не знайдено в журналі");
        return errors;
    }
    if (reversed_.contains(reversal.allocationId())) {
        errors.emplace_back("Вже знято");
        return errors;
    }
    // A shipment taken back only adds to the stock; an allocation into the
    // warehouse takes from it, so its boxes must still be there.
    if (allocation != nullptr && std::holds_alternative<ToWarehouse>(allocation->destination())) {
        const Cargo stock = stockOf(allocation->cropCode());
        if (stock.boxes < allocation->cargo().boxes) {
            errors.push_back(std::format("На складі лише {} ящ. культури {}: решту вже відвантажено", stock.boxes,
                                         allocation->cropCode()));
        }
    }
    return errors;
}

StockShipment Journal::shipmentOf(std::string_view cropCode, int boxes, const TruckId& truckId,
                                  std::optional<OperatorId> by) const {
    const Cargo stock = stockOf(cropCode);
    const Weight weight = stock.boxes > 0 ? grams(divideRounded(stock.weight.raw() * boxes, stock.boxes)) : Weight{};
    return StockShipment::create(std::string{cropCode}, {.boxes = boxes, .weight = weight}, truckId, by);
}

std::vector<std::string> Journal::validateShipment(const StockShipment& shipment) const {
    std::vector<std::string> errors = shipment.validate();
    const Cargo stock = stockOf(shipment.cropCode());
    if (shipment.cargo().boxes > stock.boxes) {
        errors.push_back(std::format("На складі лише {} ящ. культури {}", stock.boxes, shipment.cropCode()));
    }
    return errors;
}

} // namespace wms
