#include "wms/journal.h"
#include "wms/workday.h"

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <algorithm>

using namespace wms;
using namespace std::chrono;
using namespace std::chrono_literals;

namespace {

constexpr year_month_day kDate = September / 26 / 2026;
const TimePoint kMidnight = TimePoint{sys_days{kDate}};
constexpr int kBigTruck = 1'200;
const TruckDetails kDaf{.make = "DAF XF", .note = "Іван, на Київ"};
constexpr OperatorId kOksana = 1;
constexpr OperatorId kPetro = 2;

WorkDay openAtNoon() { return WorkDay{kDate, kMidnight + 12h, kOksana}; }

} // namespace

TEST(WorkDay, IsNamedByItsOpeningDateEvenWhenClosedNextMorning) {
    WorkDay day = openAtNoon();
    EXPECT_TRUE(day.isOpen());
    day.close(kMidnight + 24h + 3h, kOksana); // 03:00 of the next day
    EXPECT_FALSE(day.isOpen());
    EXPECT_EQ(day.date(), kDate);
    EXPECT_EQ(day.closedAt(), kMidnight + 27h);
}

TEST(WorkDay, HasItsOwnPrices) {
    WorkDay day = openAtNoon();
    EXPECT_FALSE(day.prices().current("raspberry").has_value()); // a new session starts empty
    day.setPrice("raspberry", hryvnias(85), kMidnight + 12h);
    EXPECT_EQ(day.prices().current("raspberry"), hryvnias(85));
}

TEST(WorkDay, RepeatedTruckKeepsPlateAndLimitButGetsANewId) {
    WorkDay yesterday{September / 25 / 2026, kMidnight - 12h, kOksana};
    const Truck original = yesterday.addTruck("BI1234AA", kBigTruck, kDaf);

    WorkDay today = openAtNoon();
    const Truck& repeated = today.repeatTruck(original);
    EXPECT_EQ(repeated.plate(), "BI1234AA");
    EXPECT_EQ(repeated.boxLimit(), kBigTruck);
    EXPECT_EQ(repeated.details(), kDaf); // usually the same driver on the same route
    EXPECT_NE(repeated.id(), original.id()); // a new trip starts empty
    EXPECT_EQ(today.trucks().size(), 1u);
}

TEST(WorkDay, CannotCloseWhileATruckAwaitsADecision) {
    WorkDay day = openAtNoon();
    day.addTruck("BI1234AA", kBigTruck);
    const auto errors = day.validateClose();
    ASSERT_EQ(errors.size(), 1u);
    EXPECT_NE(errors[0].find("BI1234AA"), std::string::npos);
    EXPECT_THROW(day.close(kMidnight + 20h, kOksana), std::logic_error);
    EXPECT_TRUE(day.isOpen());
}

TEST(WorkDay, DepartedTruckStaysInThisSession) {
    WorkDay day = openAtNoon();
    const TruckId id = day.addTruck("BI1234AA", kBigTruck).id();
    day.departTruck(id);
    EXPECT_TRUE(day.validateClose().empty());
    day.close(kMidnight + 20h, kOksana);
    EXPECT_EQ(day.findTruck(id)->status(), TruckStatus::Departed);
    EXPECT_TRUE(day.trucksForNextSession().empty());
}

TEST(WorkDay, CarriedOverTruckKeepsItsIdAndLoadsOnInTheNextSession) {
    WorkDay day = openAtNoon();
    const TruckId id = day.addTruck("BI1234AA", kBigTruck).id();
    day.carryOverTruck(id);
    day.close(kMidnight + 20h, kOksana);
    ASSERT_EQ(day.trucksForNextSession().size(), 1u);

    WorkDay next{September / 27 / 2026, kMidnight + 36h, kOksana};
    for (const Truck& truck : day.trucksForNextSession()) next.adoptTruck(truck);
    // Same id, so everything already allocated to it still counts as its load.
    ASSERT_NE(next.findTruck(id), nullptr);
    EXPECT_TRUE(next.findTruck(id)->acceptsCargo());
}

TEST(WorkDay, CarriedOverTruckKeepsItsDetails) {
    WorkDay day = openAtNoon();
    const TruckId id = day.addTruck("BI1234AA", kBigTruck, kDaf).id();
    day.carryOverTruck(id);

    WorkDay next{September / 27 / 2026, kMidnight + 36h, kOksana};
    next.adoptTruck(day.trucksForNextSession().front());
    EXPECT_EQ(next.findTruck(id)->details(), kDaf);
}

TEST(WorkDay, DepartedTruckReturnsToLoadingWhileTheSessionIsOpen) {
    WorkDay day = openAtNoon();
    const TruckId id = day.addTruck("BI1234AA", kBigTruck).id();
    day.departTruck(id);
    day.resumeTruck(id);
    EXPECT_TRUE(day.findTruck(id)->acceptsCargo());
    EXPECT_FALSE(day.validateClose().empty()); // it awaits a decision again

    day.departTruck(id);
    day.close(kMidnight + 20h, kOksana);
    // After closing only by an amendment (later): the truck has left with the session.
    EXPECT_THROW(day.resumeTruck(id), std::logic_error);
}

TEST(WorkDay, ClosedSessionRejectsChanges) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kOksana);
    EXPECT_THROW(day.close(kMidnight + 21h, kOksana), std::logic_error);
    EXPECT_THROW((void)day.addTruck("BI1234AA", kBigTruck), std::logic_error);
    EXPECT_THROW(day.setPrice("raspberry", hryvnias(85), kMidnight + 21h), std::logic_error);
}

TEST(WorkDay, RejectsUnknownTruck) {
    WorkDay day = openAtNoon();
    const Truck stranger = Truck::create("BI5678BB", kBigTruck);
    EXPECT_EQ(day.findTruck(stranger.id()), nullptr);
    EXPECT_THROW(day.departTruck(stranger.id()), std::invalid_argument);
    EXPECT_THROW(day.carryOverTruck(stranger.id()), std::invalid_argument);
    EXPECT_THROW(day.resumeTruck(stranger.id()), std::invalid_argument);
}

TEST(WorkDay, RemembersWhoOpenedAndWhoClosed) {
    WorkDay day = openAtNoon();
    EXPECT_EQ(day.openedBy(), kOksana);
    EXPECT_FALSE(day.closedBy().has_value());
    day.close(kMidnight + 20h, kPetro);
    EXPECT_EQ(day.closedBy(), kPetro);
}

TEST(WorkDay, ClosedSessionAcceptsAmendmentsAndLogsThem) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kOksana);

    const Amendment raise{.by = kPetro, .at = kMidnight + 34h, .reason = "Забули внести підняття ціни о 18:00"};
    day.setPrice("raspberry", hryvnias(90), kMidnight + 18h, raise);
    const Truck& late = day.addTruck("BI1234AA", kBigTruck, raise);
    day.departTruck(late.id(), raise);

    EXPECT_EQ(day.prices().priceAt("raspberry", kMidnight + 19h), hryvnias(90));
    EXPECT_EQ(day.findTruck(late.id())->status(), TruckStatus::Departed);
    ASSERT_EQ(day.amendments().size(), 3u);
    const AmendmentRecord& first = day.amendments().front();
    EXPECT_EQ(first.amendment.by, kPetro);
    EXPECT_EQ(first.amendment.reason, raise.reason);
    // What changed is written down too, not only why.
    EXPECT_NE(first.change.find("raspberry"), std::string::npos);
    EXPECT_NE(day.amendments()[1].change.find("BI1234AA"), std::string::npos);
    EXPECT_FALSE(day.isOpen()); // amending does not reopen the session
}

TEST(WorkDay, AmendmentNeedsOperatorAndReason) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kOksana);
    const Amendment noReason{.by = kPetro, .at = kMidnight + 34h, .reason = "  "};
    const Amendment noOperator{.by = 0, .at = kMidnight + 34h, .reason = "Причина"};
    EXPECT_THROW(day.setPrice("raspberry", hryvnias(90), kMidnight + 18h, noReason), std::invalid_argument);
    EXPECT_THROW((void)day.addTruck("BI1234AA", kBigTruck, noOperator), std::invalid_argument);
    EXPECT_TRUE(day.amendments().empty());
    EXPECT_TRUE(day.trucks().empty());
}

TEST(WorkDay, FailedAmendmentIsNotLogged) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kOksana);
    const Amendment fix{.by = kPetro, .at = kMidnight + 34h, .reason = "Причина"};
    const Truck stranger = Truck::create("BI5678BB", kBigTruck);
    EXPECT_THROW(day.departTruck(stranger.id(), fix), std::invalid_argument);
    EXPECT_TRUE(day.amendments().empty());
}

namespace {

Weighing raspberryPallet() {
    return {
        .cropCode = "raspberry",
        .gross = kilograms(185),
        .boxCount = 80,
        .tarePerBox = grams(300),
        .palletTare = kilograms(1),
    };
}

WorkDay dayWithRaspberryPrice() {
    WorkDay day = openAtNoon();
    day.setPrice("raspberry", hryvnias(85), kMidnight + 12h);
    return day;
}

} // namespace

TEST(WorkDay, OneOpenReceiptPerSupplier) {
    // The supplier came back with more pallets: continue the same receipt.
    WorkDay day = dayWithRaspberryPrice();
    const Uuid first = day.openReceipt(42).id();
    EXPECT_EQ(day.openReceipt(42).id(), first);
    EXPECT_NE(day.openReceipt(43).id(), first);
    EXPECT_EQ(day.openReceipts().size(), 2U);
}

TEST(WorkDay, WeighingTakesTheDayPriceOfThatMoment) {
    WorkDay day = dayWithRaspberryPrice();
    day.setPrice("raspberry", hryvnias(95), kMidnight + 15h);
    const Uuid id = day.openReceipt(42).id();

    day.addWeighing(id, raspberryPallet(), kMidnight + 14h);
    day.addWeighing(id, raspberryPallet(), kMidnight + 16h);

    const auto& lines = day.findReceipt(id)->weighings();
    EXPECT_EQ(lines[0].pricePerKg, hryvnias(85));
    EXPECT_EQ(lines[1].pricePerKg, hryvnias(95));
}

TEST(WorkDay, ManualPriceIsKept) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    auto raised = raspberryPallet();
    raised.pricePerKg = hryvnias(90);
    raised.priceSource = PriceSource::Manual;

    day.addWeighing(id, raised, kMidnight + 13h);
    EXPECT_EQ(day.findReceipt(id)->weighings()[0].pricePerKg, hryvnias(90));
}

TEST(WorkDay, WeighingWithoutDayPriceHasNoPrice) {
    // Allowed: a wholesale receipt needs no price; a retail one will not close.
    WorkDay day = openAtNoon();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    EXPECT_TRUE(day.findReceipt(id)->weighings()[0].pricePerKg.isZero());
}

TEST(WorkDay, CancelWeighingKeepsTheLine) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    EXPECT_TRUE(day.cancelWeighing(id, 0, Journal{}).empty()); // nothing to take back
    EXPECT_TRUE(day.findReceipt(id)->weighings()[0].cancelled);
}

TEST(WorkDay, CancelledPalletInTruckComesBackWithAReversal) {
    WorkDay day = dayWithRaspberryPrice();
    const Truck& truck = day.addTruck("BI1234AA", kBigTruck);
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    Journal journal;
    const Allocation a = Allocation::wholeWeighing(*day.findReceipt(id), 0, truck.id());
    journal.add(a);

    const auto reversals = day.cancelWeighing(id, 0, journal);
    ASSERT_EQ(reversals.size(), 1U);
    EXPECT_EQ(reversals[0].allocationId(), a.id());
    EXPECT_TRUE(day.findReceipt(id)->weighings()[0].cancelled);
}

TEST(WorkDay, PalletWithAPartInADepartedTruckCannotBeCancelled) {
    // Split between two trucks: the part that left cannot come back.
    WorkDay day = dayWithRaspberryPrice();
    const TruckId gone = day.addTruck("BI1234AA", kBigTruck).id();
    const TruckId loading = day.addTruck("BI5678BB", kBigTruck).id();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h); // 80 boxes
    Journal journal;
    const OpenReceipt& open = *day.findReceipt(id);
    const Cargo pallet = open.weighings()[0].cargo();
    const Cargo part{.boxes = 30, .weight = kilograms(60)};
    journal.add(Allocation::partOf(open, 0, part, loading));
    journal.add(Allocation::partOf(open, 0, {.boxes = pallet.boxes - part.boxes, .weight = pallet.weight - part.weight}, gone));
    day.departTruck(gone);

    const auto errors = day.validateCancel(id, 0, journal);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("BI1234AA"), std::string::npos);
}

TEST(WorkDay, PalletInADepartedTruckCannotBeCancelled) {
    WorkDay day = dayWithRaspberryPrice();
    const TruckId truck = day.addTruck("BI1234AA", kBigTruck).id();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    Journal journal;
    journal.add(Allocation::wholeWeighing(*day.findReceipt(id), 0, truck));
    day.departTruck(truck);

    const auto errors = day.validateCancel(id, 0, journal);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("BI1234AA"), std::string::npos);
    EXPECT_THROW((void)day.cancelWeighing(id, 0, journal), std::logic_error);
    EXPECT_FALSE(day.findReceipt(id)->weighings()[0].cancelled);
}

TEST(WorkDay, ClosedReceiptLeavesTheOpenList) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);

    const Receipt receipt = day.closeReceipt(id, Settlement::OnSite);
    EXPECT_EQ(receipt.id(), id);
    EXPECT_EQ(receipt.amount(), hryvnias(85 * 160));
    EXPECT_EQ(day.findReceipt(id), nullptr);
    EXPECT_NE(day.openReceipt(42).id(), id); // the next visit is a new receipt
}

TEST(WorkDay, ReceiptThatCannotCloseStaysOpen) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    EXPECT_THROW((void)day.closeReceipt(id, Settlement::OnSite), std::logic_error);
    EXPECT_NE(day.findReceipt(id), nullptr);
}

TEST(WorkDay, UnknownReceiptIsProgrammerError) {
    WorkDay day = dayWithRaspberryPrice();
    EXPECT_THROW(day.addWeighing(Uuid::generateV7(), raspberryPallet(), kMidnight + 13h), std::invalid_argument);
}

TEST(WorkDay, PaidReceiptHasOnePricePerCropAndIsPaidInFull) {
    // The day price rose while the supplier was unloading: the receipt is paid at the new one.
    WorkDay day = dayWithRaspberryPrice();
    day.setPrice("raspberry", hryvnias(95), kMidnight + 15h);
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 14h);
    day.addWeighing(id, raspberryPallet(), kMidnight + 16h);
    const std::vector<CropPrice> prices{{.cropCode = "raspberry", .pricePerKg = hryvnias(95)}};

    EXPECT_TRUE(day.validatePay(id, prices, kMidnight + 17h).empty());
    const PaidReceipt paid = day.payReceipt(id, prices, PaymentMethod::Cash, kPetro, kMidnight + 17h);

    EXPECT_EQ(paid.receipt.id(), id);
    EXPECT_EQ(paid.receipt.settlement(), Settlement::OnSite);
    for (const Weighing& w : paid.receipt.weighings()) {
        EXPECT_EQ(w.pricePerKg, hryvnias(95));
        EXPECT_EQ(w.priceSource, PriceSource::DayPrice);
    }
    EXPECT_EQ(paid.receipt.amount(), hryvnias(95 * 320));
    EXPECT_EQ(paid.payment.amount(), paid.receipt.amount());
    EXPECT_EQ(paid.payment.supplierId(), 42);
    EXPECT_EQ(paid.payment.paidBy(), kPetro);
    EXPECT_EQ(paid.payment.method(), PaymentMethod::Cash);
    EXPECT_EQ(paid.payment.createdAt(), kMidnight + 17h);
    EXPECT_NE(paid.payment.id(), id);
    EXPECT_EQ(day.findReceipt(id), nullptr);
}

TEST(WorkDay, PaidPriceOtherThanTheDayPriceIsManual) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);

    const PaidReceipt paid = day.payReceipt(id, {{.cropCode = "raspberry", .pricePerKg = hryvnias(90)}},
                                            PaymentMethod::BankTransfer, kOksana, kMidnight + 14h);
    EXPECT_EQ(paid.receipt.weighings()[0].pricePerKg, hryvnias(90));
    EXPECT_EQ(paid.receipt.weighings()[0].priceSource, PriceSource::Manual);
}

TEST(WorkDay, PaidPriceWithoutDayPriceIsManual) {
    WorkDay day = openAtNoon();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);

    const PaidReceipt paid = day.payReceipt(id, {{.cropCode = "raspberry", .pricePerKg = hryvnias(80)}},
                                            PaymentMethod::Cash, kOksana, kMidnight + 14h);
    EXPECT_EQ(paid.receipt.weighings()[0].priceSource, PriceSource::Manual);
    EXPECT_EQ(paid.payment.amount(), hryvnias(80 * 160));
}

TEST(WorkDay, ThePaymentOfAPaidReceiptNamesIt) {
    WorkDay day = openAtNoon();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);

    const PaidReceipt paid = day.payReceipt(id, {{.cropCode = "raspberry", .pricePerKg = hryvnias(90)}},
                                            PaymentMethod::Cash, kOksana, kMidnight + 14h);
    EXPECT_EQ(paid.payment.receiptId(), id);
}

TEST(WorkDay, CannotPayWithoutAPriceForEveryCrop) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    auto strawberry = raspberryPallet();
    strawberry.cropCode = "strawberry";
    day.addWeighing(id, strawberry, kMidnight + 13h);
    const std::vector<CropPrice> prices{{.cropCode = "raspberry", .pricePerKg = hryvnias(85)},
                                        {.cropCode = "blueberry", .pricePerKg = Money{}}};

    const auto errors = day.validatePay(id, prices, kMidnight + 14h);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("strawberry"), std::string::npos);
    EXPECT_THROW((void)day.payReceipt(id, prices, PaymentMethod::Cash, kOksana, kMidnight + 14h), std::logic_error);
    EXPECT_NE(day.findReceipt(id), nullptr);
}

TEST(WorkDay, CannotPayAtAZeroPrice) {
    WorkDay day = dayWithRaspberryPrice();
    const Uuid id = day.openReceipt(42).id();
    day.addWeighing(id, raspberryPallet(), kMidnight + 13h);

    const auto errors = day.validatePay(id, {{.cropCode = "raspberry", .pricePerKg = Money{}}}, kMidnight + 14h);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("raspberry"), std::string::npos);
}

TEST(WorkDay, CannotCloseWithOpenReceipts) {
    WorkDay day = dayWithRaspberryPrice();
    (void)day.openReceipt(42);
    const auto errors = day.validateClose();
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("#42"), std::string::npos);
}

// The core knows suppliers by number; the operator knows them by name.
TEST(WorkDay, OpenReceiptBlockerNamesTheSupplierWhenTheCallerKnowsTheName) {
    WorkDay day = dayWithRaspberryPrice();
    (void)day.openReceipt(42);
    const auto errors =
        day.validateClose([](SupplierId id) { return id == 42 ? std::string{"Шевченко Тарас"} : std::string{}; });
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_NE(errors[0].find("Шевченко Тарас"), std::string::npos);
    EXPECT_EQ(errors[0].find("#42"), std::string::npos);
}

TEST(WorkDay, ClosedSessionOpensNoReceipts) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kOksana);
    EXPECT_THROW((void)day.openReceipt(42), std::logic_error);
}

TEST(WorkDay, EverySessionHasItsOwnId) {
    // Stored sessions are told apart by id: two may open on the same date.
    EXPECT_EQ(openAtNoon().id().version(), 7);
    EXPECT_NE(openAtNoon().id(), openAtNoon().id());
}

TEST(WorkDay, RestoredSessionGoesOnWhereItStopped) {
    WorkDay day = dayWithRaspberryPrice();
    const Truck& truck = day.addTruck("BI1234AA", kBigTruck, kDaf);
    const Uuid receiptId = day.openReceipt(42).id();
    day.addWeighing(receiptId, raspberryPallet(), kMidnight + 13h);

    WorkDay restored = WorkDay::restore({
        .id = day.id(),
        .date = day.date(),
        .openedAt = day.openedAt(),
        .openedBy = day.openedBy(),
        .closedAt = std::nullopt,
        .closedBy = std::nullopt,
        .prices = day.prices(),
        .trucks = day.trucks(),
        .amendments = {},
        .openReceipts = day.openReceipts(),
    });
    EXPECT_EQ(restored.id(), day.id());
    EXPECT_TRUE(restored.isOpen());
    EXPECT_EQ(restored.prices().current("raspberry"), day.prices().current("raspberry"));
    ASSERT_NE(restored.findTruck(truck.id()), nullptr);
    ASSERT_NE(restored.findReceipt(receiptId), nullptr);
    // The open receipt keeps taking weighings after the restart.
    EXPECT_EQ(restored.addWeighing(receiptId, raspberryPallet(), kMidnight + 14h), 1U);
}

TEST(WorkDay, RestoredClosedSessionStaysClosed) {
    WorkDay day = openAtNoon();
    day.close(kMidnight + 20h, kPetro);
    const Amendment amendment{.by = kOksana, .at = kMidnight + 30h, .reason = "забули ціну"};
    day.setPrice("raspberry", hryvnias(80), kMidnight + 12h, amendment);

    const WorkDay restored = WorkDay::restore({
        .id = day.id(),
        .date = day.date(),
        .openedAt = day.openedAt(),
        .openedBy = day.openedBy(),
        .closedAt = day.closedAt(),
        .closedBy = day.closedBy(),
        .prices = day.prices(),
        .trucks = day.trucks(),
        .amendments = day.amendments(),
        .openReceipts = {},
    });
    EXPECT_FALSE(restored.isOpen());
    EXPECT_EQ(restored.closedBy(), kPetro);
    ASSERT_EQ(restored.amendments().size(), 1U);
    EXPECT_EQ(restored.amendments()[0].amendment.reason, "забули ціну");
}

TEST(WorkDay, RestoreRejectsInconsistentRecord) {
    const WorkDayRecord base{.id = Uuid::generateV7(), .date = kDate, .openedAt = kMidnight + 12h, .openedBy = kOksana};
    WorkDayRecord halfClosed = base;
    halfClosed.closedAt = kMidnight + 20h; // but nobody closed it
    EXPECT_THROW((void)WorkDay::restore(halfClosed), std::invalid_argument);

    WorkDayRecord closedWithReceipt = base;
    closedWithReceipt.closedAt = kMidnight + 20h;
    closedWithReceipt.closedBy = kOksana;
    closedWithReceipt.openReceipts.push_back(OpenReceipt::open(42));
    EXPECT_THROW((void)WorkDay::restore(closedWithReceipt), std::invalid_argument);

    WorkDayRecord nilId = base;
    nilId.id = Uuid{};
    EXPECT_THROW((void)WorkDay::restore(nilId), std::invalid_argument);
}

// A receipt still being weighed is a record too, even its cancelled lines.
TEST(WorkDay, MentionsACropOfAnOpenReceipt) {
    WorkDay day = openAtNoon();
    const Uuid id = day.openReceipt(42).id();
    EXPECT_FALSE(day.mentionsCrop("raspberry"));
    day.addWeighing(id,
                    {.cropCode = "raspberry",
                     .gross = kilograms(31),
                     .boxCount = 10,
                     .tarePerBox = grams(100),
                     .pricePerKg = hryvnias(85)},
                    kMidnight + 13h);
    (void)day.cancelWeighing(id, 0, Journal{});
    EXPECT_TRUE(day.mentionsCrop("raspberry"));
}

namespace {

Weighing strawberryPallet(int boxes = 60) {
    return {
        .cropCode = "strawberry",
        .gross = kilograms(150),
        .boxCount = boxes,
        .tarePerBox = grams(300),
    };
}

// A session with two trucks and a supplier unloading; pallets are added by the tests.
bool mentions(const std::vector<std::string>& errors, std::string_view fragment) {
    return std::ranges::any_of(errors, [fragment](const std::string& e) { return e.find(fragment) != std::string::npos; });
}

struct Unloading {
    WorkDay day = dayWithRaspberryPrice();
    TruckId first = day.addTruck("BI1111AA", 200).id();
    TruckId second = day.addTruck("BI2222BB", 200).id();
    Uuid receipt = day.openReceipt(42).id();
    Journal journal;

    // Weighs the pallet and allocates it the way the receiving screen does.
    std::optional<Destination> weigh(const Weighing& pallet, std::optional<Destination> target) {
        const std::size_t index = day.addWeighing(receipt, pallet, kMidnight + 13h);
        const auto allocation = day.autoAllocation(receipt, index, target, journal);
        if (!allocation) return std::nullopt;
        journal.add(*allocation);
        return allocation->destination();
    }
};

} // namespace

// Reloading (рішення 12.12): what lies in a loading truck can be taken off
// or moved elsewhere; the old record is taken back, a new one made.

TEST(WorkDay, MovedPalletLeavesOneTruckForAnother) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();

    EXPECT_TRUE(u.day.validateMove(loaded, u.second, u.journal).empty());
    const WorkDay::Move move = u.day.move(loaded, u.second, u.journal, kPetro, "довантажити BI2222BB");
    EXPECT_EQ(move.takenOff.allocationId(), loaded);
    EXPECT_EQ(move.takenOff.reversedBy(), kPetro);
    EXPECT_EQ(move.takenOff.reason(), "довантажити BI2222BB");
    const auto& moved = std::get<Allocation>(move.loaded);
    EXPECT_EQ(moved.destination(), Destination{u.second});
    EXPECT_EQ(moved.weighingIndex(), 0U);
    EXPECT_EQ(moved.allocatedBy(), kPetro);

    u.journal.add(move.takenOff);
    u.journal.add(moved);
    EXPECT_EQ(u.journal.loadOf(u.first), Cargo{});
    EXPECT_EQ(u.journal.loadOf(u.second).boxes, 80);
    EXPECT_EQ(u.journal.destinationOf(u.receipt, 0), Destination{u.second});
}

TEST(WorkDay, NothingMovesIntoOrOutOfADepartedTruck) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();

    u.day.departTruck(u.second);
    EXPECT_TRUE(mentions(u.day.validateMove(loaded, u.second, u.journal), "BI2222BB"));
    u.day.departTruck(u.first);
    EXPECT_TRUE(mentions(u.day.validateMove(loaded, ToWarehouse{}, u.journal), "BI1111AA"));
    EXPECT_TRUE(mentions(u.day.validateTakeOff(loaded, u.journal), "BI1111AA"));
    EXPECT_THROW((void)u.day.move(loaded, ToWarehouse{}, u.journal), std::logic_error);
    EXPECT_THROW((void)u.day.takeOff(loaded, u.journal), std::logic_error);
}

TEST(WorkDay, MoveNeedsAnotherPlace) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();
    EXPECT_TRUE(mentions(u.day.validateMove(loaded, u.first, u.journal), "те саме місце"));
}

TEST(WorkDay, TakenOffPalletHangsAgain) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();

    EXPECT_TRUE(u.day.validateTakeOff(loaded, u.journal).empty());
    const AllocationReversal off = u.day.takeOff(loaded, u.journal, kPetro, "місклік");
    EXPECT_EQ(off.allocationId(), loaded);
    EXPECT_EQ(off.reason(), "місклік");
    u.journal.add(off);

    EXPECT_EQ(u.journal.loadOf(u.first), Cargo{});
    EXPECT_EQ(u.journal.unallocatedOf(*u.day.findReceipt(u.receipt), "raspberry").boxes, 80);
    EXPECT_TRUE(mentions(u.day.validateTakeOff(loaded, u.journal), "Вже знято"));
}

TEST(WorkDay, ShipmentMovesBetweenTrucksButNotBackToTheWarehouse) {
    // Taking it off returns the boxes to the warehouse; a move goes to a truck.
    Unloading u;
    (void)u.weigh(raspberryPallet(), ToWarehouse{});
    const StockShipment shipment = u.journal.shipmentOf("raspberry", 10, u.first, kOksana);
    u.journal.add(shipment);

    EXPECT_TRUE(mentions(u.day.validateMove(shipment.id(), ToWarehouse{}, u.journal), "лише у вантажівку"));
    const WorkDay::Move move = u.day.move(shipment.id(), u.second, u.journal, kPetro);
    const auto& moved = std::get<StockShipment>(move.loaded);
    EXPECT_EQ(moved.truckId(), u.second);
    EXPECT_EQ(moved.cargo(), shipment.cargo());
    EXPECT_EQ(moved.shippedBy(), kPetro);

    u.journal.add(move.takenOff);
    u.journal.add(moved);
    EXPECT_EQ(u.journal.loadOf(u.first), Cargo{});
    EXPECT_EQ(u.journal.loadOf(u.second).boxes, 10);
    EXPECT_EQ(u.journal.stockOf("raspberry").boxes, 70);
}

TEST(WorkDay, UnknownRecordCannotBeMovedOrTakenOff) {
    Unloading u;
    const Uuid stranger = Uuid::generateV7();
    EXPECT_TRUE(mentions(u.day.validateTakeOff(stranger, u.journal), "не знайдено"));
    EXPECT_TRUE(mentions(u.day.validateMove(stranger, u.first, u.journal), "не знайдено"));
}

TEST(WorkDay, TruckOfAnotherDayIsNotReloadedHere) {
    Unloading u;
    const Truck stranger = Truck::create("BI9999XX", 200);
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid inFirst = u.journal.allocations().back().id();
    EXPECT_TRUE(mentions(u.day.validateMove(inFirst, stranger.id(), u.journal), "не з цієї сесії"));

    const std::size_t index = u.day.addWeighing(u.receipt, raspberryPallet(), kMidnight + 13h);
    const Allocation elsewhere = Allocation::wholeWeighing(*u.day.findReceipt(u.receipt), index, stranger.id());
    u.journal.add(elsewhere);
    EXPECT_TRUE(mentions(u.day.validateTakeOff(elsewhere.id(), u.journal), "не з цієї сесії"));
}

TEST(WorkDay, PalletGoesToTheChosenTarget) {
    Unloading u;
    EXPECT_EQ(u.weigh(raspberryPallet(), u.first), Destination{u.first});
    EXPECT_EQ(u.journal.loadOf(u.first).boxes, 80);
}

TEST(WorkDay, PalletCanGoToTheWarehouse) {
    Unloading u;
    EXPECT_EQ(u.weigh(raspberryPallet(), ToWarehouse{}), Destination{ToWarehouse{}});
}

TEST(WorkDay, WithoutATargetThePalletHangs) {
    Unloading u;
    EXPECT_EQ(u.weigh(raspberryPallet(), std::nullopt), std::nullopt);
}

TEST(WorkDay, NextPalletOfTheCropFollowsTheLastOne) {
    // The operator switched the target for strawberries; raspberries of this
    // receipt keep going where they went.
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    EXPECT_EQ(u.weigh(strawberryPallet(), u.second), Destination{u.second});
    EXPECT_EQ(u.weigh(raspberryPallet(), u.second), Destination{u.first});
}

TEST(WorkDay, LastPalletOfAnotherReceiptDoesNotCount) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    u.receipt = u.day.openReceipt(43).id();
    EXPECT_EQ(u.weigh(raspberryPallet(), u.second), Destination{u.second});
}

TEST(WorkDay, PalletWithoutRoomInTheTruckHangs) {
    // 80 + 80 fit into 200 boxes, the third pallet does not: it waits for the
    // operator instead of spilling into another truck.
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    (void)u.weigh(raspberryPallet(), u.first);
    EXPECT_EQ(u.weigh(raspberryPallet(), u.first), std::nullopt);
    EXPECT_EQ(u.journal.loadOf(u.first).boxes, 160);
    EXPECT_EQ(u.journal.unallocatedOf(*u.day.findReceipt(u.receipt), "raspberry").boxes, 80);
}

TEST(WorkDay, PalletThatJustFitsGoesIn) {
    Unloading u;
    (void)u.weigh(strawberryPallet(140), u.first);
    EXPECT_EQ(u.weigh(strawberryPallet(60), u.first), Destination{u.first});
}

TEST(WorkDay, AfterTheTruckLeftTheCropGoesToTheTarget) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    u.day.departTruck(u.first);
    EXPECT_EQ(u.weigh(raspberryPallet(), u.second), Destination{u.second});
}

TEST(WorkDay, TargetTruckThatLeftTakesNothing) {
    Unloading u;
    u.day.departTruck(u.first);
    EXPECT_EQ(u.weigh(raspberryPallet(), u.first), std::nullopt);
    EXPECT_EQ(u.weigh(raspberryPallet(), Uuid::generateV7()), std::nullopt); // not a truck of the session
}

TEST(WorkDay, HangingPalletDoesNotChangeWhereTheCropGoes) {
    // The last pallet that went somewhere decides, not the last one weighed.
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    (void)u.weigh(raspberryPallet(), std::nullopt);
    EXPECT_EQ(u.day.nextDestination(u.receipt, "raspberry", u.second, u.journal), Destination{u.first});
}

TEST(WorkDay, CancelledOrAllocatedPalletIsNotAllocatedAgain) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    EXPECT_EQ(u.day.autoAllocation(u.receipt, 0, u.first, u.journal), std::nullopt);

    const std::size_t wrong = u.day.addWeighing(u.receipt, raspberryPallet(), kMidnight + 14h);
    (void)u.day.cancelWeighing(u.receipt, wrong, u.journal);
    EXPECT_EQ(u.day.autoAllocation(u.receipt, wrong, u.first, u.journal), std::nullopt);
}

TEST(WorkDay, ShowsWhereTheNextPalletWillGo) {
    // The receiving screen says it before the pallet is weighed.
    Unloading u;
    EXPECT_EQ(u.day.nextDestination(u.receipt, "raspberry", std::nullopt, u.journal), std::nullopt);
    EXPECT_EQ(u.day.nextDestination(u.receipt, "raspberry", u.second, u.journal), Destination{u.second});
    (void)u.weigh(raspberryPallet(), u.first);
    EXPECT_EQ(u.day.nextDestination(u.receipt, "raspberry", u.second, u.journal), Destination{u.first});
}

TEST(WorkDay, CancelledPalletNoLongerLeadsTheCrop) {
    // A pallet put into the wrong truck by mistake is cancelled: the crop
    // goes to the target again, not after the mistake.
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const auto reversals = u.day.cancelWeighing(u.receipt, 0, u.journal);
    ASSERT_EQ(reversals.size(), 1U);
    u.journal.add(reversals[0]);
    EXPECT_EQ(u.journal.loadOf(u.first), Cargo{});
    EXPECT_EQ(u.day.nextDestination(u.receipt, "raspberry", u.second, u.journal), Destination{u.second});
}

TEST(WorkDay, ReceiptsAndPaymentsBelongToTheSession) {
    // Membership is a property of the record, not of its time: a clock may be off.
    WorkDay day = dayWithRaspberryPrice();
    const Uuid handedOver = day.openReceipt(42).id();
    EXPECT_EQ(day.findReceipt(handedOver)->sessionId(), day.id());
    day.addWeighing(handedOver, raspberryPallet(), kMidnight + 13h);
    EXPECT_EQ(day.closeReceipt(handedOver, Settlement::HandedOver).sessionId(), day.id());

    const Uuid paidOnSite = day.openReceipt(43).id();
    day.addWeighing(paidOnSite, raspberryPallet(), kMidnight + 14h);
    const PaidReceipt paid = day.payReceipt(paidOnSite, {{.cropCode = "raspberry", .pricePerKg = hryvnias(85)}},
                                            PaymentMethod::Cash, kPetro, kMidnight + 15h);
    EXPECT_EQ(paid.receipt.sessionId(), day.id());
    EXPECT_EQ(paid.payment.sessionId(), day.id());
}

TEST(WorkDay, AutoAllocationAndCancelRememberTheOperator) {
    WorkDay day = dayWithRaspberryPrice();
    const TruckId truck = day.addTruck("BI1234AA", kBigTruck).id();
    const Uuid id = day.openReceipt(42).id();
    const std::size_t index = day.addWeighing(id, raspberryPallet(), kMidnight + 13h);
    Journal journal;
    const auto allocation = day.autoAllocation(id, index, truck, journal, kPetro);
    ASSERT_TRUE(allocation.has_value());
    EXPECT_EQ(allocation->allocatedBy(), kPetro);
    journal.add(*allocation);

    const auto reversals = day.cancelWeighing(id, index, journal, kOksana);
    ASSERT_EQ(reversals.size(), 1U);
    EXPECT_EQ(reversals[0].reversedBy(), kOksana);
}

// Splitting (рішення 12.12): some boxes come off the record onto the scale;
// their net is measured, the rest is what the record weighed minus it.

TEST(WorkDay, PartWeighedOnTheScaleGoesToAnotherTruck) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first); // 80 boxes, 160 kg net
    const Uuid loaded = u.journal.allocations().back().id();
    const WorkDay::PartOnScale part{.boxes = 10, .gross = grams(23'000), .tarePerBox = grams(300)};
    EXPECT_EQ(part.net(), grams(20'000));

    EXPECT_TRUE(u.day.validateSplit(loaded, part, u.second, u.journal).empty());
    const WorkDay::Split split = u.day.split(loaded, part, u.second, u.journal, kPetro, "добрати BI2222BB");
    EXPECT_EQ(split.takenOff.allocationId(), loaded);
    EXPECT_EQ(split.takenOff.reason(), "добрати BI2222BB");
    const auto& rest = std::get<Allocation>(split.rest);
    EXPECT_EQ(rest.destination(), Destination{u.first});
    EXPECT_EQ(rest.cargo(), (Cargo{.boxes = 70, .weight = grams(140'000)}));
    EXPECT_EQ(rest.weighingIndex(), 0U);
    EXPECT_EQ(rest.allocatedBy(), kPetro);
    ASSERT_TRUE(split.part.has_value());
    const auto& moved = std::get<Allocation>(*split.part);
    EXPECT_EQ(moved.destination(), Destination{u.second});
    EXPECT_EQ(moved.cargo(), (Cargo{.boxes = 10, .weight = grams(20'000)}));
    EXPECT_EQ(moved.weighingIndex(), 0U);

    // Saved in this order, each record passes the journal's pallet checks.
    const OpenReceipt& open = *u.day.findReceipt(u.receipt);
    u.journal.add(split.takenOff);
    EXPECT_TRUE(u.journal.validateAllocation(rest, open).empty());
    u.journal.add(rest);
    EXPECT_TRUE(u.journal.validateAllocation(moved, open).empty());
    u.journal.add(moved);
    EXPECT_EQ(u.journal.loadOf(u.first).boxes, 70);
    EXPECT_EQ(u.journal.loadOf(u.second).boxes, 10);
    EXPECT_EQ(u.journal.loadOf(u.first).weight + u.journal.loadOf(u.second).weight, grams(160'000));
}

TEST(WorkDay, PartTakenOffTheTruckHangs) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();
    const WorkDay::Split split = u.day.split(
        loaded, {.boxes = 30, .gross = grams(69'000), .tarePerBox = grams(300)}, std::nullopt, u.journal);
    EXPECT_FALSE(split.part.has_value());

    u.journal.add(split.takenOff);
    u.journal.add(std::get<Allocation>(split.rest));
    EXPECT_EQ(u.journal.loadOf(u.first), (Cargo{.boxes = 50, .weight = grams(100'000)}));
    EXPECT_EQ(u.journal.unallocatedOf(*u.day.findReceipt(u.receipt), "raspberry"),
              (Cargo{.boxes = 30, .weight = grams(60'000)}));
}

TEST(WorkDay, PartMustBeLessThanTheWholeRecord) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();
    const auto check = [&](WorkDay::PartOnScale part) { return u.day.validateSplit(loaded, part, u.second, u.journal); };

    EXPECT_TRUE(mentions(check({.boxes = 0, .gross = grams(5'000), .tarePerBox = grams(300)}), "скільки ящиків"));
    EXPECT_TRUE(mentions(check({.boxes = 80, .gross = grams(184'000), .tarePerBox = grams(300)}), "увесь запис"));
    EXPECT_TRUE(mentions(check({.boxes = 90, .gross = grams(184'000), .tarePerBox = grams(300)}), "лише 80"));
    EXPECT_TRUE(mentions(check({.boxes = 10, .gross = grams(3'000), .tarePerBox = grams(300)}), "більшою за нуль"));
    // 10 boxes cannot weigh all the 160 kg: nothing would be left for 70.
    EXPECT_TRUE(mentions(check({.boxes = 10, .gross = grams(163'000), .tarePerBox = grams(300)}), "не можуть важити"));
    EXPECT_THROW((void)u.day.split(loaded, {.boxes = 0, .gross = grams(5'000), .tarePerBox = grams(300)}, u.second,
                                   u.journal),
                 std::logic_error);
}

TEST(WorkDay, SplitFollowsTheMoveRules) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    const Uuid loaded = u.journal.allocations().back().id();
    const WorkDay::PartOnScale part{.boxes = 10, .gross = grams(23'000), .tarePerBox = grams(300)};

    EXPECT_TRUE(mentions(u.day.validateSplit(loaded, part, u.first, u.journal), "те саме місце"));
    u.day.departTruck(u.second);
    EXPECT_TRUE(mentions(u.day.validateSplit(loaded, part, u.second, u.journal), "BI2222BB"));
    EXPECT_TRUE(mentions(u.day.validateSplit(Uuid::generateV7(), part, ToWarehouse{}, u.journal), "не знайдено"));
    u.day.departTruck(u.first);
    EXPECT_TRUE(mentions(u.day.validateSplit(loaded, part, std::nullopt, u.journal), "BI1111AA"));
}

TEST(WorkDay, ShipmentSplitsBetweenTrucksOrReturnsPartToTheWarehouse) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), ToWarehouse{}); // 80 boxes, 160 kg in stock
    const StockShipment shipment = u.journal.shipmentOf("raspberry", 20, u.first, kOksana); // 40 kg
    u.journal.add(shipment);
    const WorkDay::PartOnScale part{.boxes = 5, .gross = grams(11'500), .tarePerBox = grams(300)};

    EXPECT_TRUE(mentions(u.day.validateSplit(shipment.id(), part, ToWarehouse{}, u.journal), "лише у вантажівку"));
    const WorkDay::Split split = u.day.split(shipment.id(), part, u.second, u.journal, kPetro);
    const auto& rest = std::get<StockShipment>(split.rest);
    EXPECT_EQ(rest.truckId(), u.first);
    EXPECT_EQ(rest.cargo(), (Cargo{.boxes = 15, .weight = grams(30'000)}));
    const auto& moved = std::get<StockShipment>(*split.part);
    EXPECT_EQ(moved.truckId(), u.second);
    EXPECT_EQ(moved.cargo(), (Cargo{.boxes = 5, .weight = grams(10'000)}));

    // Taking part off sends it back to the warehouse.
    const WorkDay::Split back = u.day.split(shipment.id(), part, std::nullopt, u.journal);
    u.journal.add(back.takenOff);
    u.journal.add(std::get<StockShipment>(back.rest));
    EXPECT_EQ(u.journal.loadOf(u.first).boxes, 15);
    EXPECT_EQ(u.journal.stockOf("raspberry"), (Cargo{.boxes = 65, .weight = grams(130'000)}));
}

// A receipt opened for the wrong supplier gets the right one while it is open:
// on paper the receipt is written out again, here nothing is in the journal yet.

TEST(WorkDay, OpenReceiptGetsTheRightSupplier) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    EXPECT_TRUE(u.day.validateChangeSupplier(u.receipt, 7).empty());
    u.day.changeSupplier(u.receipt, 7);
    EXPECT_EQ(u.day.findReceipt(u.receipt)->supplierId(), 7);
    // The old supplier has no open receipt now: choosing that supplier opens a new one.
    EXPECT_NE(u.day.openReceipt(42).id(), u.receipt);
}

TEST(WorkDay, SupplierChangeKeepsOneOpenReceiptPerSupplier) {
    Unloading u;
    const Uuid other = u.day.openReceipt(7).id();
    EXPECT_TRUE(mentions(u.day.validateChangeSupplier(u.receipt, 42), "той самий"));
    EXPECT_TRUE(mentions(u.day.validateChangeSupplier(u.receipt, 7), "#7"));
    EXPECT_TRUE(mentions(u.day.validateChangeSupplier(u.receipt, 7, [](SupplierId) { return "Мельник"; }), "Мельник"));
    EXPECT_THROW(u.day.changeSupplier(u.receipt, 7), std::logic_error);
    EXPECT_EQ(u.day.findReceipt(other)->supplierId(), 7);
    EXPECT_THROW(u.day.changeSupplier(Uuid::generateV7(), 9), std::invalid_argument);
}

// A receipt nobody needs (opened by mistake, or every pallet cancelled) is
// thrown away, as a paper one is torn up; otherwise it would block closing the session.

TEST(WorkDay, EmptyReceiptIsDiscarded) {
    Unloading u;
    EXPECT_TRUE(u.day.validateDiscardReceipt(u.receipt).empty());
    u.day.discardReceipt(u.receipt);
    EXPECT_EQ(u.day.findReceipt(u.receipt), nullptr);
    u.day.departTruck(u.first);
    u.day.departTruck(u.second);
    EXPECT_TRUE(u.day.validateClose().empty());
}

TEST(WorkDay, ReceiptWithOnlyCancelledPalletsIsDiscarded) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), u.first);
    for (const AllocationReversal& r : u.day.cancelWeighing(u.receipt, 0, u.journal)) u.journal.add(r);
    EXPECT_TRUE(u.day.validateDiscardReceipt(u.receipt).empty());
    u.day.discardReceipt(u.receipt);
    EXPECT_TRUE(u.day.openReceipts().empty());
}

TEST(WorkDay, ReceiptWithAPalletIsNotDiscarded) {
    Unloading u;
    (void)u.weigh(raspberryPallet(), std::nullopt);
    EXPECT_TRUE(mentions(u.day.validateDiscardReceipt(u.receipt), "анулюйте"));
    EXPECT_THROW(u.day.discardReceipt(u.receipt), std::logic_error);
    EXPECT_THROW(u.day.discardReceipt(Uuid::generateV7()), std::invalid_argument);
}
