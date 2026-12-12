#pragma once

#include "wms/cargo.h"
#include "wms/receipt.h"
#include "wms/supplier.h"
#include "wms/transaction.h"
#include "wms/uuid.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wms {

// A receipt still being weighed. One operator keeps several open at once: two
// big suppliers unloading in turns and a retail one with a couple of boxes in
// between. Unlike Receipt it changes, so it is not a journal record; closing
// turns it into an immutable Receipt.
class OpenReceipt {
public:
    // The id is final from the start: pallets may go into a truck before the
    // receipt is closed, and their allocations point at this id.
    // Throws std::invalid_argument for a nil id or no supplier.
    // sessionId: the work day it is weighed in; the closed Receipt keeps it.
    OpenReceipt(Uuid id, TimePoint openedAt, SupplierId supplierId, std::vector<Weighing> weighings,
                std::optional<Uuid> sessionId = std::nullopt);

    [[nodiscard]] static OpenReceipt open(SupplierId supplierId, std::optional<Uuid> sessionId = std::nullopt);

    [[nodiscard]] const Uuid& id() const noexcept { return id_; }
    [[nodiscard]] TimePoint openedAt() const noexcept { return openedAt_; }
    [[nodiscard]] SupplierId supplierId() const noexcept { return supplierId_; }
    [[nodiscard]] const std::optional<Uuid>& sessionId() const noexcept { return sessionId_; }
    [[nodiscard]] const std::vector<Weighing>& weighings() const noexcept { return weighings_; }
    // Without cancelled lines.
    [[nodiscard]] Cargo total() const noexcept;
    [[nodiscard]] Cargo cargoOf(std::string_view cropCode) const noexcept;
    // Crops of the counted lines, in the order they were first weighed.
    [[nodiscard]] std::vector<std::string> crops() const;

    // Returns the index of the new line. Throws std::invalid_argument when
    // Weighing::validate() is not empty: the UI shows those errors first.
    std::size_t add(Weighing weighing);
    // Throws std::out_of_range for an index outside the receipt.
    void cancel(std::size_t index);
    // Opened for the wrong supplier: the receipt keeps its id, time and lines,
    // so allocations of its pallets still point at it. WorkDay checks the rules.
    // Throws std::invalid_argument for no supplier.
    void changeSupplier(SupplierId supplierId);
    // A retail receipt is paid at one price per crop: every counted line of the
    // crop gets it. Cancelled lines keep theirs, as a trace of the mistake.
    void setPrice(std::string_view cropCode, Money pricePerKg, PriceSource source) noexcept;

    // Operator-facing: why it cannot be closed with this settlement yet.
    [[nodiscard]] std::vector<std::string> validateClose(Settlement settlement) const;
    // Same id and time as when it was opened: the receipt is that visit.
    // Throws std::logic_error when validateClose() is not empty.
    [[nodiscard]] Receipt close(Settlement settlement) const;

private:
    [[nodiscard]] Receipt toReceipt(Settlement settlement) const;

    Uuid id_;
    TimePoint openedAt_;
    SupplierId supplierId_;
    std::vector<Weighing> weighings_;
    std::optional<Uuid> sessionId_;
};

} // namespace wms
