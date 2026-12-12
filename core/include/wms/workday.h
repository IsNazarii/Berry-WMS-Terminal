#pragma once

#include "wms/journal.h"
#include "wms/open_receipt.h"
#include "wms/operator.h"
#include "wms/payment.h"
#include "wms/pricing.h"
#include "wms/truck.h"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace wms {

// A change to a closed session: allowed, but it must say who made it, when and why.
struct Amendment {
    OperatorId by = 0;
    TimePoint at;
    std::string reason;
};

struct AmendmentRecord {
    Amendment amendment;
    std::string change; // what was changed, written by WorkDay itself
};

// The price per kg the operator settles a retail receipt at, for one crop.
struct CropPrice {
    std::string cropCode;
    Money pricePerKg;
};

// "Pay" closes a retail receipt and pays it in full at once.
struct PaidReceipt {
    Receipt receipt;
    Payment payment;
};

// Everything a session consists of, as storage keeps it; see WorkDay::restore().
struct WorkDayRecord {
    Uuid id;
    std::chrono::year_month_day date;
    TimePoint openedAt;
    OperatorId openedBy = 0;
    std::optional<TimePoint> closedAt;
    std::optional<OperatorId> closedBy;
    DayPrices prices;
    std::vector<Truck> trucks;
    std::vector<AmendmentRecord> amendments;
    std::vector<OpenReceipt> openReceipts;
};

// One working session of the collection point. It opens around noon, may run
// until the next morning and is named by the date it opened. Suppliers and
// their debts live in the journal and span all sessions; prices and trucks
// belong to a session.
class WorkDay {
public:
    // The date is passed in rather than derived from `openedAt`: the core does
    // not know the local time zone, the UI does.
    // The session gets a fresh UUIDv7: sessions are opened offline, and two
    // may share a date (closed by mistake and opened again).
    WorkDay(std::chrono::year_month_day date, TimePoint openedAt, OperatorId openedBy);

    // A session read back from storage, open or closed, exactly as it was:
    // nothing is re-checked against the rules that let it get there. Throws
    // std::invalid_argument for a record no session could be in (closed only
    // half-way, or closed with receipts still open).
    [[nodiscard]] static WorkDay restore(WorkDayRecord record);

    [[nodiscard]] const Uuid& id() const noexcept { return id_; }

    [[nodiscard]] std::chrono::year_month_day date() const noexcept { return date_; }
    [[nodiscard]] TimePoint openedAt() const noexcept { return openedAt_; }
    [[nodiscard]] std::optional<TimePoint> closedAt() const noexcept { return closedAt_; }
    [[nodiscard]] bool isOpen() const noexcept { return !closedAt_.has_value(); }
    [[nodiscard]] OperatorId openedBy() const noexcept { return openedBy_; }
    [[nodiscard]] std::optional<OperatorId> closedBy() const noexcept { return closedBy_; }

    [[nodiscard]] const DayPrices& prices() const noexcept { return prices_; }
    // Changes of an open session only; throws std::logic_error once it is closed.
    void setPrice(std::string cropCode, Money pricePerKg, TimePoint at);

    [[nodiscard]] const std::vector<Truck>& trucks() const noexcept { return trucks_; }
    [[nodiscard]] const Truck* findTruck(const TruckId& id) const noexcept;

    // All of these throw std::logic_error once the session is closed.
    const Truck& addTruck(std::string plate, int boxLimit, TruckDetails details = {});
    // Same plate, box limit and details as a truck of an earlier session, but a
    // new trip: new id, empty.
    const Truck& repeatTruck(const Truck& earlier);
    // A truck carried over from the previous session: same id, so its load so far still counts.
    const Truck& adoptTruck(const Truck& carriedOver);

    // The operator's decision for every truck still loading when the session
    // ends. Throw std::invalid_argument for a truck of another session.
    void departTruck(const TruckId& id);
    void carryOverTruck(const TruckId& id);
    // Back to loading after a misclicked decision (рішення 12.12). Only while
    // the session is open: a closed one is fixed by an amendment.
    void resumeTruck(const TruckId& id);

    // Receipts being weighed right now, several at once. They belong to the
    // session: it cannot be closed while any of them is open.
    [[nodiscard]] const std::vector<OpenReceipt>& openReceipts() const noexcept { return openReceipts_; }
    [[nodiscard]] const OpenReceipt* findReceipt(const Uuid& id) const noexcept;
    // Whether an open receipt names the crop, cancelled lines included; closed
    // receipts are the journal's (Journal::mentionsCrop).
    [[nodiscard]] bool mentionsCrop(std::string_view cropCode) const noexcept;

    // The supplier's open receipt, or a new one: a supplier never has two.
    // The reference is valid until the next change of open receipts.
    // Throws std::logic_error once the session is closed.
    const OpenReceipt& openReceipt(SupplierId supplierId);
    // Operator-facing: another supplier, and one without an open receipt of
    // their own (a supplier never has two). `supplierName` as in validateClose().
    // Throws std::invalid_argument for a receipt not open here.
    [[nodiscard]] std::vector<std::string> validateChangeSupplier(
        const Uuid& receiptId, SupplierId supplierId,
        const std::function<std::string(SupplierId)>& supplierName = {}) const;
    // The receipt was opened for the wrong supplier. Nothing is in the journal
    // yet, so it is simply corrected, as a paper receipt is written out again.
    // Throws std::logic_error when validateChangeSupplier() is not empty or the session is closed.
    void changeSupplier(const Uuid& receiptId, SupplierId supplierId);
    // Operator-facing: a receipt can be thrown away only with no pallet in it
    // that counts (none weighed, or every one cancelled). Such a receipt can
    // never be closed, and would keep the session from closing.
    // Throws std::invalid_argument for a receipt not open here.
    [[nodiscard]] std::vector<std::string> validateDiscardReceipt(const Uuid& receiptId) const;
    // The receipt leaves the open list for good, as a paper one is torn up.
    // Cancelled pallets that were in a truck keep their records in the journal
    // (allocation and its reversal); the history then no longer knows their supplier.
    // Throws std::logic_error when validateDiscardReceipt() is not empty or the session is closed.
    void discardReceipt(const Uuid& receiptId);
    // A weighing at the day price takes the price in effect at `at`; a manual
    // price is kept. Without a day price the line stays unpriced: fine for
    // wholesale, a retail receipt will not close. Returns the line index.
    // All of these throw std::invalid_argument for a receipt that is not open.
    std::size_t addWeighing(const Uuid& receiptId, Weighing weighing, TimePoint at);
    // Operator-facing: Journal::validateCancel() plus the truck: berries that
    // left with it cannot be taken back.
    [[nodiscard]] std::vector<std::string> validateCancel(const Uuid& receiptId, std::size_t index,
                                                          const Journal& journal) const;
    // Returns the reversals of the pallet's allocations, one per part, empty
    // when it had none: the caller puts them into the journal together with
    // saving the session. Throws std::logic_error when validateCancel() is not empty.
    [[nodiscard]] std::vector<AllocationReversal> cancelWeighing(const Uuid& receiptId, std::size_t index,
                                                                 const Journal& journal,
                                                                 std::optional<OperatorId> by = std::nullopt);

    // Auto-allocation from the receiving screen. A pallet goes where the last
    // allocated pallet of its crop in this receipt went, so one supplier's
    // berries stay together; otherwise to `target`, the operator's choice.
    // A truck that left no longer leads. nullopt when there is nowhere to go.
    [[nodiscard]] std::optional<Destination> nextDestination(const Uuid& receiptId, std::string_view cropCode,
                                                             std::optional<Destination> target,
                                                             const Journal& journal) const;
    // The allocation for the pallet just weighed; nullopt leaves it hanging for
    // the allocation screen: nowhere to go, or the truck has no room for all
    // its boxes. Never spills into another truck: the operator decides that.
    [[nodiscard]] std::optional<Allocation> autoAllocation(const Uuid& receiptId, std::size_t index,
                                                           std::optional<Destination> target, const Journal& journal,
                                                           std::optional<OperatorId> by = std::nullopt) const;
    // Reloading (рішення 12.12). A loading record is an allocation from a
    // receipt or a shipment from the warehouse, named by its id. It can be
    // taken off (the berries hang again or go back to the warehouse) or moved:
    // taken off and loaded elsewhere as a new record with the same cargo, so
    // the history keeps both. `reason` is the operator's optional note.
    // Nothing changes here: the caller puts the records into the journal together.
    struct Move {
        AllocationReversal takenOff;
        std::variant<Allocation, StockShipment> loaded;
    };
    // Operator-facing: the record is in force and lies in a truck of this
    // session that still loads (or in the warehouse).
    [[nodiscard]] std::vector<std::string> validateTakeOff(const Uuid& recordId, const Journal& journal) const;
    // Throws std::logic_error when validateTakeOff() is not empty.
    [[nodiscard]] AllocationReversal takeOff(const Uuid& recordId, const Journal& journal,
                                             std::optional<OperatorId> by = std::nullopt,
                                             std::string_view reason = {}) const;
    // validateTakeOff() plus the new place: another one, a truck of this session
    // that still loads or the warehouse; a shipment goes only into a truck.
    // The truck's box limit is not checked, as with any allocation: overload is shown, not refused.
    [[nodiscard]] std::vector<std::string> validateMove(const Uuid& recordId, const Destination& to,
                                                        const Journal& journal) const;
    // Throws std::logic_error when validateMove() is not empty.
    [[nodiscard]] Move move(const Uuid& recordId, const Destination& to, const Journal& journal,
                            std::optional<OperatorId> by = std::nullopt, std::string_view reason = {}) const;

    // Boxes taken off a loading record and weighed on their own. Weight comes
    // only from the scale (рішення 12.12): splitting by boxes would guess.
    struct PartOnScale {
        int boxes = 0;
        Weight gross;
        Weight tarePerBox;
        [[nodiscard]] Weight net() const noexcept { return gross - tarePerBox * boxes; }
    };
    // A split takes the record back and makes two: the rest stays where it was
    // (the record minus the part, so the parts add up to the receipt exactly)
    // and the weighed part goes elsewhere, or nowhere when it is taken off.
    struct Split {
        AllocationReversal takenOff;
        std::variant<Allocation, StockShipment> rest;
        std::optional<std::variant<Allocation, StockShipment>> part;
    };
    // validateTakeOff(), the part is less than the record in boxes and in
    // weight, and `to` (when given) passes validateMove()'s place rules.
    [[nodiscard]] std::vector<std::string> validateSplit(const Uuid& recordId, const PartOnScale& part,
                                                         const std::optional<Destination>& to,
                                                         const Journal& journal) const;
    // Save takenOff, rest, part in this order: each passes the journal's pallet checks.
    // Throws std::logic_error when validateSplit() is not empty.
    [[nodiscard]] Split split(const Uuid& recordId, const PartOnScale& part, const std::optional<Destination>& to,
                              const Journal& journal, std::optional<OperatorId> by = std::nullopt,
                              std::string_view reason = {}) const;

    // The receipt leaves the open list; the caller puts it into the journal.
    // Throws std::logic_error when OpenReceipt::validateClose() is not empty.
    [[nodiscard]] Receipt closeReceipt(const Uuid& receiptId, Settlement settlement);
    // Retail closing: one price per crop for all its pallets in the receipt.
    // A price equal to the day price at `at` counts as the day price, any
    // other is manual. Operator-facing: a crop without a positive price, then
    // OpenReceipt::validateClose(). Crops not in the receipt are ignored.
    [[nodiscard]] std::vector<std::string> validatePay(const Uuid& receiptId, const std::vector<CropPrice>& prices,
                                                       TimePoint at) const;
    // The receipt leaves the open list; the caller puts both into the journal.
    // Throws std::logic_error when validatePay() is not empty.
    [[nodiscard]] PaidReceipt payReceipt(const Uuid& receiptId, const std::vector<CropPrice>& prices,
                                         PaymentMethod method, OperatorId paidBy, TimePoint at);

    // Operator-facing: why the session cannot be closed yet; empty when it can.
    // The core knows suppliers only by number: `supplierName` lets the caller name the
    // supplier of an open receipt; without it, or for an empty name, the number is shown.
    [[nodiscard]] std::vector<std::string> validateClose(
        const std::function<std::string(SupplierId)>& supplierName = {}) const;
    // Throws std::logic_error when validateClose() is not empty or already closed.
    void close(TimePoint at, OperatorId by);

    // The same changes as an amendment: allowed in a closed session too, and
    // logged with what was changed. Throw std::invalid_argument without an
    // operator or a reason; a change that fails is not logged.
    void setPrice(std::string cropCode, Money pricePerKg, TimePoint at, const Amendment& amendment);
    const Truck& addTruck(std::string plate, int boxLimit, const Amendment& amendment, TruckDetails details = {});
    void departTruck(const TruckId& id, const Amendment& amendment);
    void carryOverTruck(const TruckId& id, const Amendment& amendment);
    [[nodiscard]] const std::vector<AmendmentRecord>& amendments() const noexcept { return amendments_; }

    [[nodiscard]] std::vector<Truck> trucksForNextSession() const;

private:
    void requireOpen() const;
    // Checks the amendment, applies `change` and logs it with `description`.
    template <class Change>
    void amend(const Amendment& amendment, std::string description, Change change);
    [[nodiscard]] Truck& truck(const TruckId& id);
    [[nodiscard]] std::vector<OpenReceipt>::iterator receipt(const Uuid& id);
    [[nodiscard]] const OpenReceipt& receipt(const Uuid& id) const;
    // A copy of the open receipt at the operator's prices.
    [[nodiscard]] OpenReceipt priced(const Uuid& receiptId, const std::vector<CropPrice>& prices,
                                     TimePoint at) const;
    // A truck of this session that still loads; the warehouse always takes berries.
    [[nodiscard]] bool accepts(const Destination& destination) const noexcept;
    // Why berries can neither come off nor go onto the place; nullopt when they can.
    [[nodiscard]] std::optional<std::string> whyNotReloading(const Destination& place) const;
    // Why the record cannot go to `to`: the same place, a shipment back to the
    // warehouse, or a truck that does not load here.
    [[nodiscard]] std::optional<std::string> whyNotMovedTo(const Uuid& recordId, const Destination& to,
                                                           const Journal& journal) const;

    Uuid id_;
    std::chrono::year_month_day date_;
    TimePoint openedAt_;
    OperatorId openedBy_;
    std::optional<TimePoint> closedAt_;
    std::optional<OperatorId> closedBy_;
    DayPrices prices_;
    std::vector<Truck> trucks_;
    std::vector<AmendmentRecord> amendments_;
    std::vector<OpenReceipt> openReceipts_;
};

} // namespace wms
