#pragma once

#include "wms/cargo.h"
#include "wms/operator.h"
#include "wms/receipt.h"
#include "wms/shipment.h"
#include "wms/transaction.h"
#include "wms/truck.h"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>

namespace wms {

// The point has one warehouse (cold storage). When freezers are built this
// becomes a warehouse id; Destination keeps every place spelled out by type.
struct ToWarehouse {
    bool operator==(const ToWarehouse&) const noexcept = default;
};

// Where berries from a receipt go: straight into a truck (cross-docking) or
// into the warehouse to be shipped out later. A variant instead of a special
// "warehouse id" makes the compiler check that every place is handled.
using Destination = std::variant<TruckId, ToWarehouse>;

// Records that part of a receipt went into a truck or the warehouse.
// Loading facts are kept as separate records rather than a counter on Truck,
// so two offline terminals loading the same truck never lose each other's data.
class Allocation final : public Transaction {
public:
    // allocatedBy: the operator who loaded the berries; nullopt only for records
    // from before operators were kept. Throws std::invalid_argument for an id <= 0.
    Allocation(Uuid id, TimePoint createdAt, Uuid receiptId, Destination destination, std::string cropCode,
               Cargo cargo, std::optional<std::size_t> weighingIndex,
               SyncStatus syncStatus = SyncStatus::Pending, std::optional<OperatorId> allocatedBy = std::nullopt);

    // The factories take a closed Receipt or an OpenReceipt alike. The terminal
    // always passes the operator; the default is there for tests.

    // A whole weighing (usually a pallet) goes to the destination unchanged.
    // Throws std::out_of_range for an index outside the receipt.
    template <WeighedReceipt R>
    [[nodiscard]] static Allocation wholeWeighing(const R& receipt, std::size_t weighingIndex,
                                                  Destination destination, std::optional<OperatorId> by = std::nullopt);
    // Part of a weighing: boxes taken off the pallet and weighed on their own,
    // so `part` is measured, not split. Journal::validateAllocation() checks
    // it against what is still left on the pallet.
    // Throws std::out_of_range for an index outside the receipt.
    template <WeighedReceipt R>
    [[nodiscard]] static Allocation partOf(const R& receipt, std::size_t weighingIndex, Cargo part,
                                           Destination destination, std::optional<OperatorId> by = std::nullopt);
    // `boxes` boxes of a crop from anywhere in the receipt; their weight is the
    // crop's net weight split proportionally by boxes.
    // Throws std::invalid_argument when the receipt has no such crop.
    template <WeighedReceipt R>
    [[nodiscard]] static Allocation boxesOf(const R& receipt, std::string_view cropCode, int boxes,
                                            Destination destination, std::optional<OperatorId> by = std::nullopt);
    // Same, but the weight is split from what is still `available` of the crop
    // (see Journal::unallocatedOf), so taking the last boxes takes exactly the
    // remaining weight and rounding never loses or invents grams.
    // With nothing available the weight is zero and validate() reports it.
    template <WeighedReceipt R>
    [[nodiscard]] static Allocation boxesOf(const R& receipt, std::string_view cropCode, int boxes,
                                            Destination destination, const Cargo& available,
                                            std::optional<OperatorId> by = std::nullopt);

    [[nodiscard]] const Uuid& receiptId() const noexcept { return receiptId_; }
    [[nodiscard]] const Destination& destination() const noexcept { return destination_; }
    [[nodiscard]] const std::string& cropCode() const noexcept { return cropCode_; }
    [[nodiscard]] const Cargo& cargo() const noexcept { return cargo_; }
    // Set when the berries came off one weighing: all of it or a part.
    [[nodiscard]] std::optional<std::size_t> weighingIndex() const noexcept { return weighingIndex_; }
    [[nodiscard]] std::optional<OperatorId> allocatedBy() const noexcept { return allocatedBy_; }

    [[nodiscard]] TransactionKind kind() const noexcept override { return TransactionKind::Allocation; }
    // Moving berries does not change what we owe the supplier.
    [[nodiscard]] Money balanceEffect() const noexcept override { return Money{}; }
    [[nodiscard]] std::vector<std::string> validate() const override;
    [[nodiscard]] std::string describe() const override;

private:
    Uuid receiptId_;
    Destination destination_;
    std::string cropCode_;
    Cargo cargo_;
    std::optional<std::size_t> weighingIndex_;
    std::optional<OperatorId> allocatedBy_;
};

// Takes an allocation back: the berries are free again, as if never allocated.
// The allocation itself stays in the journal, so the mistake can still be seen.
// Made when a weighing that already went into a truck turns out to be wrong,
// or when berries are taken off a truck or moved to another one.
// A StockShipment is taken back the same way: it allocates warehouse stock to
// a truck, and its boxes return to the warehouse. Ids never clash, so one
// record type serves both; allocationId() names either.
class AllocationReversal final : public Transaction {
public:
    // reversedBy: as Allocation's allocatedBy. reason: the operator's optional
    // note ("місклік", "довантажили іншу"), kept trimmed; empty when none.
    AllocationReversal(Uuid id, TimePoint createdAt, Uuid allocationId, SyncStatus syncStatus = SyncStatus::Pending,
                       std::optional<OperatorId> reversedBy = std::nullopt, std::string_view reason = {});

    [[nodiscard]] static AllocationReversal of(const Allocation& allocation,
                                               std::optional<OperatorId> by = std::nullopt,
                                               std::string_view reason = {});
    [[nodiscard]] static AllocationReversal of(const StockShipment& shipment,
                                               std::optional<OperatorId> by = std::nullopt,
                                               std::string_view reason = {});

    [[nodiscard]] const Uuid& allocationId() const noexcept { return allocationId_; }
    [[nodiscard]] std::optional<OperatorId> reversedBy() const noexcept { return reversedBy_; }
    [[nodiscard]] const std::string& reason() const noexcept { return reason_; }

    [[nodiscard]] TransactionKind kind() const noexcept override { return TransactionKind::AllocationReversal; }
    [[nodiscard]] Money balanceEffect() const noexcept override { return Money{}; }
    [[nodiscard]] std::vector<std::string> validate() const override;
    [[nodiscard]] std::string describe() const override;

private:
    Uuid allocationId_;
    std::optional<OperatorId> reversedBy_;
    std::string reason_;
};

// Templates live in the header: they are instantiated for each receipt type.

template <WeighedReceipt R>
Allocation Allocation::wholeWeighing(const R& receipt, std::size_t weighingIndex, Destination destination,
                                     std::optional<OperatorId> by) {
    const Weighing& weighing = receipt.weighings().at(weighingIndex);
    return Allocation{Uuid::generateV7(), Clock::now(), receipt.id(),       destination, weighing.cropCode,
                      weighing.cargo(),   weighingIndex, SyncStatus::Pending, by};
}

template <WeighedReceipt R>
Allocation Allocation::partOf(const R& receipt, std::size_t weighingIndex, Cargo part, Destination destination,
                              std::optional<OperatorId> by) {
    const Weighing& weighing = receipt.weighings().at(weighingIndex);
    return Allocation{Uuid::generateV7(), Clock::now(), receipt.id(), destination, weighing.cropCode,
                      part,               weighingIndex, SyncStatus::Pending, by};
}

template <WeighedReceipt R>
Allocation Allocation::boxesOf(const R& receipt, std::string_view cropCode, int boxes, Destination destination,
                               std::optional<OperatorId> by) {
    return boxesOf(receipt, cropCode, boxes, destination, receipt.cargoOf(cropCode), by);
}

template <WeighedReceipt R>
Allocation Allocation::boxesOf(const R& receipt, std::string_view cropCode, int boxes, Destination destination,
                               const Cargo& available, std::optional<OperatorId> by) {
    if (receipt.cargoOf(cropCode).boxes <= 0) throw std::invalid_argument("Receipt has no boxes of the requested crop");

    const Weight weight =
        available.boxes > 0 ? grams(divideRounded(available.weight.raw() * boxes, available.boxes)) : Weight{};
    return Allocation{Uuid::generateV7(), Clock::now(), receipt.id(), destination, std::string{cropCode},
                      {.boxes = boxes, .weight = weight}, std::nullopt, SyncStatus::Pending, by};
}

} // namespace wms
