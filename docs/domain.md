# Доменна модель (`core/`)

Ядро — бібліотека `wms_core`, namespace `wms`, чистий C++20 без Qt. Заголовки —
`core/include/wms/*.h`, реалізація — `core/src/*.cpp`, тести — `tests/*_test.cpp`.

Документ описує кожен клас: навіщо він, які має дані, правила та інваріанти.
Приклади коду — ілюстративні й відповідають реальному API.

## Зміст

1. [Словник предметної області](#1-словник-предметної-області)
2. [Карта класів](#2-карта-класів)
3. [Базові типи: `Quantity`, `Cargo`, `Uuid`](#3-базові-типи)
4. [Довідники: `Supplier`, `Operator`, `Crop`, `CropKeys`](#4-довідники)
5. [Транзакції: `Transaction` і нащадки](#5-транзакції)
6. [Чек: `Weighing`, `OpenReceipt`, `Receipt`, `ReceiptDocument`](#6-чек)
7. [Розподіл: `Allocation`, `Destination`, `StockShipment`](#7-розподіл-і-склад)
8. [Вантажівка: `Truck`](#8-вантажівка)
9. [Журнал: `Journal`](#9-журнал)
10. [Ціни: `DayPrices`](#10-ціни)
11. [Сесія: `WorkDay`, `Amendment`, `SessionSummary`, `LoadingHistory`](#11-сесія)
12. [Ваги: `IScaleDriver`, `SimulatedScaleDriver`, `StabilityDetector`, кадри ІЕ-04](#12-ваги)
13. [Утиліти тексту](#13-утиліти-тексту)
14. [Наскрізні сценарії](#14-наскрізні-сценарії)

---

## 1. Словник предметної області

| Термін | Значення | У коді |
|---|---|---|
| Постачальник | людина чи господарство, що привозить ягоду | `Supplier` |
| Оператор | приймальник за терміналом | `Operator` |
| Сесія | робочий день пункту: відкривається ~в обід, може тривати до ранку | `WorkDay` |
| Культура | малина / полуниця / лохина, додаються протягом сезону; код рядком (`"raspberry"`) | `Crop`, `std::string cropCode` |
| Зважування | одне зважування на вагах, зазвичай палета однієї культури | `Weighing` |
| Чек | усі зважування одного постачальника за один приїзд | `OpenReceipt` → `Receipt` |
| Роздріб | ціна відома, розрахунок на місці або борг | `Settlement::OnSite` |
| Опт | лише вага, розрахунок поза терміналом | `Settlement::HandedOver` |
| Вантажівка | машина, яку завантажують ягодою | `Truck` |
| Розподіл | частина чека пішла у вантажівку або на склад | `Allocation` |
| Склад | холодильна камера, живе між сесіями | `ToWarehouse`, `Journal::stockOf` |
| Зняття (сторно розподілу; в UI — «знято») | розподіл чи відвантаження скасовано: ягода знову вільна або повернулась на склад | `AllocationReversal` |
| Перевантаження | зняти з однієї вантажівки й покласти в іншу — два записи | `WorkDay::move` |
| Поділ на вагах | частину ящиків запису зважують окремо: вона йде в іншу вантажівку (або знімається), решта лишається — три записи | `WorkDay::split` |
| Відвантаження | зі складу у вантажівку | `StockShipment` |
| Поправка | зміна в уже закритій сесії з поясненням | `Amendment` |

## 2. Карта класів

```mermaid
classDiagram
    direction TB

    class Transaction {
        <<abstract>>
        -Uuid id_
        -TimePoint createdAt_
        -SyncStatus syncStatus_
        +kind()* TransactionKind
        +balanceEffect()* Money
        +validate()* vector~string~
        +describe()* string
        +isValid() bool
        +markSynced()
    }
    class Receipt {
        -SupplierId supplierId_
        -Settlement settlement_
        -vector~Weighing~ weighings_
        +total() Cargo
        +cargoOf(crop) Cargo
        +amount() Money
    }
    class Payment {
        -SupplierId supplierId_
        -Money amount_
        -PaymentMethod method_
        -OperatorId paidBy_
        -optional~Uuid~ sessionId_
        -optional~Uuid~ receiptId_
    }
    class Allocation {
        -Uuid receiptId_
        -Destination destination_
        -string cropCode_
        -Cargo cargo_
        -optional~size_t~ weighingIndex_
        -optional~OperatorId~ allocatedBy_
        +wholeWeighing(receipt, i, dest, by)$
        +partOf(receipt, i, part, dest, by)$
        +boxesOf(receipt, crop, n, dest, by)$
    }
    class AllocationReversal {
        -Uuid allocationId_
        -optional~OperatorId~ reversedBy_
        -string reason_
        +of(allocation|shipment, by, reason)$
    }
    class StockShipment {
        -string cropCode_
        -Cargo cargo_
        -TruckId truckId_
        -optional~OperatorId~ shippedBy_
    }
    Transaction <|-- Receipt
    Transaction <|-- Payment
    Transaction <|-- Allocation
    Transaction <|-- AllocationReversal
    Transaction <|-- StockShipment

    class IScaleDriver {
        <<interface>>
        +name()* string
        +open()* bool
        +close()*
        +isOpen()* bool
        +read()* optional~ScaleReading~
    }
    class SimulatedScaleDriver
    class SerialScaleDriver {
        <<infra, Qt>>
    }
    IScaleDriver <|-- SimulatedScaleDriver
    IScaleDriver <|-- SerialScaleDriver

    class OpenReceipt {
        -Uuid id_
        -TimePoint openedAt_
        -SupplierId supplierId_
        -vector~Weighing~ weighings_
        +add(Weighing) size_t
        +cancel(i)
        +changeSupplier(id)
        +setPrice(crop, price, source)
        +validateClose(Settlement)
        +close(Settlement) Receipt
    }
    class Weighing {
        <<struct>>
        +net() Weight
        +amount() Money
        +validate()
    }
    class Journal {
        +add(Receipt|Payment|Allocation|AllocationReversal|StockShipment) bool
        +balanceOf(supplier) Money
        +historyOf(supplier) Transaction*[]
        +loadOf(truck) Cargo
        +stockOf(crop) Cargo
        +findReceipt(id) Receipt*
        +paymentFor(receiptId) Payment*
        +unallocatedOf(...) Cargo
        +destinationOf(receipt, i) Destination?
        +allocationsOf(receipt, i) Allocation*[]
        +leftOnPallet(receipt, i) Cargo
        +waitingForAllocation() Receipt*[]
        +validateAllocation(...)
        +validateCancel(...)
        +validateReversal(r)
        +validateShipment(...)
    }
    class WorkDay {
        -DayPrices prices_
        -vector~Truck~ trucks_
        -vector~OpenReceipt~ openReceipts_
        -vector~AmendmentRecord~ amendments_
        +openReceipt(supplier)
        +addWeighing(id, w, at)
        +closeReceipt(id, settlement) Receipt
        +payReceipt(id, prices, method, by, at) PaidReceipt
        +validateClose(supplierName)
        +close(at, by)
    }
    class Truck {
        -TruckId id_
        -string plate_
        -int boxLimit_
        -TruckDetails details_
        -TruckStatus status_
        +fillPercent(loaded) int
        +isOverloaded(loaded) bool
    }
    class DayPrices {
        -vector~PriceChange~ history_
        +priceAt(crop, t) optional~Money~
    }

    OpenReceipt "1" *-- "*" Weighing
    Receipt "1" *-- "*" Weighing
    OpenReceipt ..> Receipt : close()
    WorkDay *-- DayPrices
    WorkDay *-- "*" Truck
    WorkDay *-- "*" OpenReceipt
    Journal o-- "*" Transaction
    Allocation ..> Truck : TruckId
```

Файли: кожен клас має пару `core/include/wms/<name>.h` / `core/src/<name>.cpp`
(`Weighing` і `Receipt` — в `receipt.h`, `DayPrices` — в `pricing.h`, `StockShipment` — в `shipment.h`,
ваги — в `scale.h`, кадри індикатора ІЕ-04 — в `ie04.h`). `SerialScaleDriver` — в `infra/` (Qt SerialPort).

---

## 3. Базові типи

### 3.1 `Quantity<Tag>` — гроші і вага (`quantity.h`)

Строго типізоване ціле число в найменшій одиниці:

```cpp
template <class Tag> class Quantity { std::int64_t raw_; ... };
using Money  = Quantity<MoneyTag>;   // копійки
using Weight = Quantity<WeightTag>;  // грами
```

- **Чому цілі:** `0.1 + 0.2 != 0.3` у `double`; для грошей це неприпустимо.
- **Чому шаблон з тегом:** `Money` і `Weight` — різні типи на етапі компіляції, тож
  `hryvnias(5) + kilograms(2)` не компілюється (статичний поліморфізм).
- Конструктор з числа приватний — значення створюються лише через іменовані фабрики:
  `kopecks(n)`, `hryvnias(n)`, `grams(n)`, `kilograms(n)` або `Quantity::fromRaw(n)`.
- Операції: `+ - += -=`, унарний `-`, множення на ціле, порівняння `<=>`,
  `isZero/isPositive/isNegative`.

Допоміжні функції:

| Функція | Що робить |
|---|---|
| `divideRounded(a, b)` | ділення з комерційним округленням (половина — від нуля) |
| `costOf(weight, pricePerKg)` | `грами × коп/кг ÷ 1000`, округлено до копійки |
| `formatMoney(m)` | `"1234.50 грн"` |
| `formatWeight(w)` | `"12.345 кг"` |
| `displayKilograms(w)`, `displayHryvnias(m)` (`display_format.h`) | як на екрані й чеку: `"142,6"`, `"8 823,00"` — кома, вузькі пробіли між тисячами, мінус U+2212, без одиниці |
| `parseMoney("85,50")` | ввід оператора: `85`, `85.5`, `85,50`; кома або крапка; від'ємні й сміття → `nullopt` |
| `parseWeight("185,4")` | те саме в кілограмах, до грама (3 знаки) |

`parseMoney` і `parseWeight` мають спільний розбір `parseFixed(text, digits)`: `"85.5"` означає
85 грн **50** коп (дробова частина доповнюється нулями), зайві знаки після коми — помилка,
переповнення `int64` — помилка.

### 3.2 `Cargo` — вантаж у двох вимірах (`cargo.h`)

```cpp
struct Cargo { int boxes = 0; Weight weight; };
```

Оператор рахує ящики (ліміт вантажівки — у ящиках), а гроші й склад рахуються у вазі, тому кількість
ягоди завжди описується парою. Має `+=`, `-=`, `==`.

### 3.3 `Uuid` — ідентифікатор записів (`uuid.h`)

RFC 9562, **версія 7**: перші 48 біт — Unix-час у мілісекундах, далі версія, 74 випадкові біти
і варіант `10xx`.

- Id сортуються за часом створення — зручно для індексу БД і черги синхронізації.
- Генерує клієнт (офлайн), тому два термінали ніколи не видадуть однаковий id.
- `generateV7()` — справжній (випадковість з `thread_local std::mt19937_64`, засіяного
  `std::random_device`); `generateV7(time, randA, randB)` — детермінований для тестів.
- `parse("018f…")` приймає канонічну форму 8-4-4-4-12 без урахування регістру; `toString()`.
- `version()`, `isNil()`, `timestamp()`, порівняння `<=>` (потрібне для `std::set`).

---

## 4. Довідники

### 4.1 `Supplier` (`supplier.h`)

`id` (`SupplierId = int64`), `fullName`, `phone` (необов'язковий).

`matches(query)` — пошук оператора: точний id (`"42"`) **або** частина імені без урахування
регістру, включно з кирилицею (`"шевч"` знайде «Шевченко Тарас»). Використовує `containsIgnoreCase`.

Новий постачальник додається прямо з пошуку на терміналі:

- `validateNewSupplier(name, phone, existing)` — ім'я обов'язкове; дубль після нормалізації
  (`squeezeSpaces` + `foldCase`) відхиляється з порадою дописати, чим людина відрізняється (село, по батькові);
  телефон необов'язковий, але якщо є — лише цифри й `+ - ( )` пробіл, не менше 10 цифр.
- `nextSupplierId(existing)` — найбільший id + 1. Два термінали офлайн можуть видати однаковий —
  це вирішуватиме sync.

### 4.2 `Operator` (`operator.h`)

`id`, `name`, `pin` (4–6 цифр, інакше `std::invalid_argument`).

PIN — **підтвердження «хто»**, не захист: 4–6 цифр перебираються миттєво, тож хешування лише
створювало б ілюзію безпеки. Проте PIN приватний і не показується — UI має лише `checkPin(pin)`;
`pinForStorage()` існує тільки для запису в базу (назва сама каже, кому він). Перевірку робить UI; ядро далі отримує вже підтверджений `OperatorId`.

### 4.3 `Crop` (`crop.h`)

`code` — ключ, яким культуру називають записи журналу (`"raspberry"`); `name` — що бачить оператор.
Обидва непорожні, інакше `std::invalid_argument`. Культури змінюються протягом сезону, тому це довідник
у базі, а не список у програмі. `archived` — культура прихована: на ній є записи, тож її не видаляють
(старі чеки показують назву), але оператор її більше не обирає.

**Прибрати культуру** (помилка в назві або її не прийматимуть найближчим часом): якщо жоден запис її
не називає (`Journal::mentionsCrop` — рядки чеків, включно з анульованими, розподіли, відвантаження;
`WorkDay::mentionsCrop` — відкриті чеки) — рядок видаляється; інакше — `archived`. `validateRemoveCrop(code, journal)`
не пускає, поки культура є на складі (склад показує лише видимі культури — ящики зникли б з екрана).
Ціни дня записами не вважаються. Повернути приховану — додати ту саму назву: `findCropNamed` знаходить її
(і приховані теж), `validateNewCrop` таку назву пропускає, і повертається та сама культура з тим самим кодом.

`validateNewCrop(name, existing)` — назва обов'язкова; дубль після нормалізації (`squeezeSpaces` +
`foldCase`: «Малина» = « малина ») відхиляється. Порівнюється і з назвами, і з кодами наявних культур:
код, зайнятий старішою культурою під іншою назвою, злив би дві культури в журналі.

`cropCodeFor(name)` — код культури, доданої на терміналі: **нормалізована назва** («Чорна смородина» →
`чорна смородина`). Тож два термінали, що офлайн додали ту саму культуру, отримають той самий код, і після
синхронізації їхні записи зійдуться в одній культурі.

### 4.4 `CropKeys` (`crop_keys.h`)

Які культури — кнопки на «Прийомі» (решта в меню «Ще»). `use(code)` — культуру зважили, задали їй ціну
чи обрали з меню: вона стає найсвіжішою, а якщо не була кнопкою — займає місце кнопки, використаної
**найдавніше** (ніколи не використана — найдавніша; з кількох таких іде крайня права). Інші кнопки не
рухаються. Саме давність, а не частота: культура, чий сезон скінчився, звільняє місце одразу, а не після того,
як нова наздожене її кількістю зважувань. `fill(catalogue)` прибирає зниклі культури й заповнює вільні місця
першими з довідника. `keys()`/`recent()` термінал зберігає між запусками й передає в конструктор.

---

## 5. Транзакції

### 5.1 `Transaction` — абстрактна база (`transaction.h`)

Спільне для кожного запису, що потрапляє в журнал і синхронізується:

| Поле | Тип | Призначення |
|---|---|---|
| `id_` | `Uuid` | UUIDv7, ключ ідемпотентності |
| `createdAt_` | `TimePoint` | коли створено |
| `syncStatus_` | `SyncStatus::Pending / Synced` | outbox для синхронізації |

Чисті віртуальні методи (**динамічний поліморфізм**):

| Метод | `Receipt` | `Payment` | `Allocation` | `AllocationReversal` | `StockShipment` |
|---|---|---|---|---|---|
| `kind()` | `Receipt` | `Payment` | `Allocation` | `AllocationReversal` | `Shipment` |
| `balanceEffect()` | `+amount()` | `−amount` | `0` | `0` | `0` |
| `validate()` | див. нижче | постачальник, сума > 0 | чек, місце, культура, ящики, вага | розподіл вказано | культура, вантажівка, ящики, вага |
| `describe()` | текст чека з рядками | «Виплата готівкою: …» | «Розподіл …: N ящ. → вантажівка/склад» | «Скасування розподілу …» | «Відвантаження зі складу …» |

Невіртуальний `isValid()` = `validate().empty()`.

**Захист від slicing:** конструктор і копіювання базового класу `protected`, тому скопіювати
`Transaction&` у `Transaction` неможливо — лише через конкретний нащадок. Усі нащадки `final`.

Записи **незмінні**: єдина зміна після створення — `markSynced()`.

### 5.2 `Payment` (`payment.h`)

Гроші, видані постачальнику: `supplierId`, `amount`, `method` (`Cash` / `BankTransfer`),
`paidBy` — оператор, що видав гроші (коли в касі не сходиться, це перше питання).
Зменшує борг: `balanceEffect() = −amount`. Фабрика `Payment::create(...)` видає свіжий UUIDv7.
`receiptId` — чек, який виплата закрила («Оплатити»); порожній для авансу з «Каси». `Journal::paymentFor(receiptId)`
знаходить її для копії чека (див. [§6.5](#65-receiptdocument--чек-на-папері-receipt_documenth)).
`paidBy <= 0` — `std::invalid_argument`: UI передає вже підтвердженого оператора, тож його відсутність — баг.
`sessionId` — робочий день, у якому видано гроші; порожній, якщо сесію не відкрито («Каса» працює й без неї).

---

## 6. Чек

### 6.1 `Weighing` — одне зважування (`receipt.h`)

| Поле | Зміст |
|---|---|
| `cropCode` | одна культура (різні культури завжди важаться окремо) |
| `gross` | брутто з ваг |
| `boxCount`, `tarePerBox` | кількість ящиків і вага порожнього ящика |
| `palletTare` | вага палети; оператор вводить щоразу, 0 — без палети |
| `pricePerKg` | **знімок** ціни на момент прийому; 0 для опту |
| `priceSource` | `DayPrice` або `Manual` (при «Оплатити» задано ціну, відмінну від денної; на чеку не видно) |
| `weightSource` | `Scale` або `Manual` (ручне введення маркується) |
| `cancelled` | анульовано: рядок лишається, але ніде не рахується |

Обчислення:

```
tare()   = boxCount × tarePerBox + palletTare
net()    = gross − tare()
amount() = costOf(net(), pricePerKg)     // округлено до копійки на кожен рядок
cargo()  = {boxCount, net()}
```

`validate()` перевіряє лише вагу (культура, брутто > 0, ящики > 0, тара ≥ 0, нетто > 0);
правило про ціну залежить від режиму чека, тому воно в `Receipt`.

**Чому анулювання, а не видалення.** `Allocation` посилається на зважування за *індексом*.
Видалення зсунуло б індекси й «перенесло» палету в чужу вантажівку. Анульований рядок лишається на
місці, тому індекси стабільні, а слід помилки видно. «Перенести в інший чек» = анулювати тут
і додати там.

### 6.2 `OpenReceipt` — чек, що зважується (`open_receipt.h`)

Змінний об'єкт (тому **не** `Transaction` і не в журналі). Оператор може тримати кілька
відкритих чеків одночасно.

- `OpenReceipt::open(supplier, sessionId = nullopt)` — новий id і час. **Id остаточний з самого початку**: палети
  можуть піти у вантажівку ще до закриття, і їхні `Allocation` посилаються на цей id. `WorkDay::openReceipt` передає
  свій id як `sessionId`, і закритий `Receipt` його зберігає.
- Повний конструктор `OpenReceipt(id, openedAt, supplier, weighings, sessionId)` — для відновлення після
  перезапуску (`SqliteSessionStore` читає відкриті чеки разом із сесією).
- `add(weighing)` → індекс рядка; кидає `invalid_argument`, якщо `weighing.validate()` не порожній.
- `cancel(i)` — позначає рядок анульованим.
- `changeSupplier(id)` — чек відкрито не на того постачальника: id, час і рядки лишаються (розподіли палет посилаються
  на чек, не на постачальника); правила — у `WorkDay::validateChangeSupplier`.
- `total()`, `cargoOf(crop)` — без анульованих рядків.
- `crops()` — культури врахованих рядків у порядку першого зважування (рядки діалогу «Оплатити»).
- `setPrice(crop, price, source)` — одна ціна на всі враховані рядки культури; анульовані зберігають
  свою (слід помилки).
- `validateClose(settlement)` — причини, чому не можна закрити (українською).
- `close(settlement)` → незмінний `Receipt` з **тим самим id і часом відкриття**.
  Для опту ціни в рядках обнуляються (зважування брали денну ціну, але опт оцінюється поза
  терміналом).

```mermaid
stateDiagram-v2
    [*] --> Відкритий: WorkDay::openReceipt(supplier)
    Відкритий --> Відкритий: addWeighing / cancelWeighing / Allocation з відкритого
    Відкритий --> Закритий: payReceipt (роздріб + виплата) | closeReceipt(HandedOver)\n(лише якщо validatePay / validateClose порожній)
    Закритий --> [*]: Journal::add(Receipt)
```

### 6.3 `Receipt` — закритий чек (`receipt.h`)

`Transaction` з полями `supplierId`, `settlement`, `weighings` (усі, включно з анульованими) і `sessionId`.

- **`sessionId`** — робочий день, до якого належить чек (рішення 28.10). Належність — властивість запису, а не його
  часу: годинник термінала може збитися, а забутий чек вносять пізніше поправкою в ту саму, вже закриту сесію.
  Порожній лише для чеків поза сесією (тести, записи до міграції без відповідної сесії).

- `total()`, `cargoOf(crop)`, `net()` — без анульованих.
- `amount()` — сума рядків; **0 для опту** (термінал не знає ціни).
- `balanceEffect() = amount()` — роздрібний чек збільшує борг перед постачальником.

`validate()`:

- обрано постачальника;
- є хоча б одне неанульоване зважування;
- кожне неанульоване зважування валідне;
- роздріб: ціна > 0 у кожному рядку; опт: ціна **має бути** 0.

Помилки рядків префіксуються номером: «Зважування 2: Ціна за кг має бути більшою за нуль».

### 6.5 `ReceiptDocument` — чек на папері (`receipt_document.h`)

Що саме друкується, вирішує ядро, а малює infra (`paintReceipt`, ціль `wms_print`). `makeReceiptDocument(receipt, supplier, crops, payment, printed)` → `ReceiptDocument`:

- назви культур замість кодів (з довідника, приховані теж; культура не з довідника — кодом);
- анульовані рядки не друкуються й не лишають дірки в нумерації (`ReceiptLine::number`);
- підсумки за культурами (`ReceiptCropTotal`) і загальний;
- походження ціни (`DayPrice`/`Manual`) на папері не видно; в опту цін нема (`priced()`);
- `payment` (`ReceiptPaymentInfo`: спосіб, сума, коли, хто) — з `Journal::paymentFor`; у старих чеків і опту — нема;
- `printed` (`ReceiptPrintInfo`: коли, хто, `copy`) — передрук позначається «КОПІЯ», щоб один чек не виглядав як два.

### 6.4 Концепт `WeighedReceipt`

```cpp
template <class R>
concept WeighedReceipt = requires(const R& r, std::string_view crop) {
    { r.id() }          -> std::convertible_to<const Uuid&>;
    { r.weighings() }   -> std::convertible_to<const std::vector<Weighing>&>;
    { r.cargoOf(crop) } -> std::same_as<Cargo>;
};
```

Його задовольняють і `Receipt`, і `OpenReceipt`, хоча спільного базового класу вони не мають.
Завдяки цьому фабрики `Allocation` і перевірки `Journal` працюють з обома — **статичний
поліморфізм** через concept.

---

## 7. Розподіл і склад

### 7.1 `Destination` (`allocation.h`)

```cpp
struct ToWarehouse {};
using Destination = std::variant<TruckId, ToWarehouse>;
```

Замість «магічного id складу» — `std::variant`. `std::visit` з перевантаженими лямбдами змушує
компілятор перевірити, що оброблено кожне місце (статичний поліморфізм). Коли з'являться
морозильні камери, `ToWarehouse` отримає id.

### 7.2 `Allocation`

Факт: частина чека пішла у вантажівку або на склад. Поля: `receiptId`, `destination`, `cropCode`,
`cargo`, `weighingIndex` (є, коли ягода з однієї палети — цілої чи її частини), `allocatedBy` — хто вантажив.

Два способи створення (шаблонні, приймають будь-який `WeighedReceipt`):

| Фабрика | Що бере | Вага |
|---|---|---|
| `wholeWeighing(receipt, i, dest)` | зважування `i` цілком | нетто цього зважування |
| `partOf(receipt, i, part, dest)` | частину палети `i` (ящики зняли й зважили окремо) | виміряна на вагах, `part.weight` |
| `boxesOf(receipt, crop, n, dest)` | `n` ящиків культури з будь-яких палет чека | пропорційно: `вага × n ÷ ящики` |
| `boxesOf(receipt, crop, n, dest, available)` | те саме, але від **залишку** | `available.weight × n ÷ available.boxes` |

**Чому ділити від залишку.** Нехай у чеку 3 ящики по 10 кг, розподіляємо по одному. Якщо щоразу
ділити від усієї культури з округленням, сума трьох частин може не дорівнювати цілому. Коли
ж ділимо від того, що лишилось, останній ящик забирає рівно залишок — грами не губляться й не
з'являються. Тому рекомендований шлях — `Journal::boxesOf(...)`, який сам підставляє залишок.

`balanceEffect() = 0`: переміщення ягоди не змінює борг.

**Хто вантажив** (`allocatedBy`, як і `reversedBy`, `shippedBy` нижче) — `std::optional<OperatorId>`: `nullopt` лише
у записів, зроблених до міграції 12; оператора їм не вигадують (на відміну від `Payment::paidBy`, де всі старі
виплати справді видав єдиний оператор альфи). Id ≤ 0 — `std::invalid_argument`. У фабриках це останній параметр
зі значенням `std::nullopt` за замовчуванням — щоб не переписувати сотню викликів у тестах; ціна — компілятор не
нагадає його передати, тож кожне місце в `Terminal`, де ці записи створюються, передає `currentOperatorId_`.

**Чому розподіл — окремий запис, а не лічильник у вантажівці:** два офлайн-термінали, що вантажать
одну вантажівку, не перезапишуть дані один одного (див. [architecture.md §4](architecture.md#4-модель-даних-журнал-фактів)).

### 7.3 `AllocationReversal` (`allocation.h`)

Зняття (сторно) розподілу: `allocationId`, `reversedBy` (хто зняв) і `reason` — необов'язкова причина від оператора
(«місклік», «довантажили іншу»; пробіли стискаються, порожньо — без причини; міграція 13). Сам розподіл лишається
в журналі (слід помилки видно), але `Journal` його більше не рахує — ягода знову вільна, палету можна розподілити заново.
Потрібне, щоб анулювати помилкову палету, яку авторозподіл уже поклав у вантажівку, і для перевантаження (`WorkDay::move`).

**Знімає й відвантаження зі складу** (`of(StockShipment)`, рішення 12.12): відвантаження — теж розподіл, лише зі складу,
тож окремий клас не потрібен; UUID записів не перетинаються, і `allocationId` називає будь-який із них. Зняте
відвантаження не рахується у вантажівці, ящики повертаються в залишок складу.
Порядок не важливий: якщо sync привезе сторно раніше за розподіл, розподіл просто не рахуватиметься.

### 7.4 `StockShipment` (`shipment.h`)

Зі складу у вантажівку поточної сесії: `cropCode`, `cargo`, `truckId`, `shippedBy`. Без посилання на чек — на складі
ящики однієї культури вже не розрізняються за постачальником. Рекомендоване створення —
`Journal::shipmentOf(crop, n, truck, by)` (вага пропорційно від складського залишку). Без `sessionId` —
належність до дня історія складу визначає за часом закриття сесії (див. `LoadingHistory`); `sessionId`, як у чека
й виплати, варто додати разом із sync.

---

## 8. Вантажівка

### `Truck` (`truck.h`)

| Поле | Зміст |
|---|---|
| `id_` | `TruckId = Uuid` — вантажівки створюються на будь-якому терміналі офлайн |
| `plate_` | номер, обов'язковий |
| `boxLimit_` | ліміт **лише в ящиках** (> 0): саме ящики оператор рахує при завантаженні; кг — довідково |
| `details_` | `TruckDetails {make, note}` — марка і вільний текст «водій / куди їде», необов'язкові |
| `status_` | `Loading` → `Departed` або `CarriedOver`; конструктор приймає статус для вантажівки, прочитаної зі сховища |

```mermaid
stateDiagram-v2
    [*] --> Loading: addTruck / repeatTruck / adoptTruck
    Loading --> Departed: depart()
    Loading --> CarriedOver: carryOver()
    Departed --> Loading: resumeLoading()\n(місклік, сесія відкрита)
    CarriedOver --> Loading: resumeLoading()\n(місклік, сесія відкрита)
    CarriedOver --> Loading: adoptTruck() у наступній сесії\n(той самий id)
    Departed --> [*]
```

- `depart()` / `carryOver()` дозволені лише з `Loading` (інакше `logic_error`).
- `resumeLoading()` — навпаки, повертає на завантаження з `Departed` чи `CarriedOver` (рішення 12.12: помилково
  натиснули «Відправити»/«Перенести»); з `Loading` — `logic_error`. Завантаження при цьому не змінюється: його ніхто не знімав.
- `acceptsCargo()` — лише у стані `Loading`.
- **Завантаження не зберігається** у вантажівці — його дає `Journal::loadOf(id)`. Методи вантажівки
  приймають завантаження параметром:
  - `boxesLeft(loaded)` — скільки ящиків ще влізе (від'ємне = переповнення);
  - `isOverloaded(loaded)` — ящиків більше за ліміт (вага не враховується);
  - `fillPercent(loaded)` — за ящиками, може бути > 100.

---

## 9. Журнал

### `Journal` (`journal.h`)

Append-only сховище фактів. Для кожного типу — окреме перевантаження `add` і окремий вектор
(**статичний поліморфізм через перевантаження**): запитам не потрібно вгадувати тип за
`Transaction&`. Спільна множина `ids_` забезпечує ідемпотентність — `add` повертає `false`,
якщо такий UUID уже є.

**Запити (усе обчислюється):**

| Метод | Результат |
|---|---|
| `balanceOf(supplier)` | Σ `balanceEffect()` чеків і виплат постачальника; + ми винні, − переплачено |
| `historyOf(supplier)` | чеки й виплати постачальника як `const Transaction*`, за часом — звідки баланс |
| `loadOf(truck)` | Σ розподілів у вантажівку + Σ відвантажень зі складу у вантажівку |
| `stockOf(crop)` | розподіли на склад − відвантаження; може бути від'ємним після офлайн-конфлікту |
| `unallocatedOf(receiptId, crop)` | скільки культури з закритого чека ще не розподілено |
| `unallocatedOf(openReceipt, crop)` | те саме для відкритого чека |
| `allocationsOf(receiptId, i)` | чинні розподіли палети `i` — ціла або її частини, від найстаршого; порожньо, якщо вільна |
| `leftOnPallet(receipt, i)` | що з палети `i` ще не розподілено: уся, поки вільна; решта розділеної; нічого в анульованої (для `Receipt` і `OpenReceipt`). «Решту N ящ. →» на «Розподілі» — `Allocation::partOf` рівно на це |
| `destinationOf(receiptId, i)` | куди пішла палета; розділена — куди пішла її остання частина |
| `reversalsOf(receiptId, i, by)` | сторно кожного розподілу палети (усіх частин); порожньо, якщо вона вільна |
| `allocations()`, `shipments()` | сирі записи для історії (`std::span`, у порядку додавання), сторновані розподіли теж |
| `reversalFor(recordId)` | зняття розподілу чи відвантаження, або `nullptr` |
| `findAllocation(id)`, `findShipment(id)` | запис вантаження за id (знятий теж) або `nullptr` |
| `findReceipt(id)` | закритий чек з журналу або `nullptr` |
| `paymentFor(receiptId)` | виплата, що закрила чек («Оплатити»), або `nullptr` (опт, старі виплати) — для копії чека |
| `waitingForAllocation()` | закриті чеки, у яких лишились нерозподілені ящики (екран «Розподіл») |
| `mentionsCrop(crop)` | чи називає культуру хоч один запис (рядки чеків, розподіли, відвантаження) |
| `receiptsOf(session)`, `paymentsOf(session)` | закриті чеки й виплати робочого дня — за їхнім `sessionId`, не за часом |
| `placementOf(receiptId)` | `Placement {inTrucks, inWarehouse}` — що з чека (закритого чи відкритого) вже у вантажівках і на складі |
| `size()` | кількість записів |

Усі запити рахують лише **несторновані** розподіли (приватний `activeAllocations()` —
`std::views::filter` над вектором), крім `mentionsCrop`: запис із назвою культури лишається.

**Фабрики з правильним поділом ваги:** `boxesOf(receiptId | openReceipt, crop, n, dest)`,
`shipmentOf(crop, n, truck)`.

**Перевірки для оператора** (повертають список причин; `add` їх *навмисно не викликає*):

| Метод | Правила |
|---|---|
| `validateAllocation(a)` | власний `a.validate()`; чек є в журналі; палета не анульована, на ній ще є ящики, частина не більша за те, що лишилось на палеті (див. нижче); ящиків культури не більше, ніж лишилось |
| `validateAllocation(a, openReceipt)` | те саме для відкритого чека (кидає, якщо `a` від іншого чека) |
| `validateCancel(openReceipt, i)` | не анульовано вже; кожен розподіл палети (ціла чи частини) можна сторнувати (`validateReversal`); після анулювання ящиків культури лишиться не менше, ніж розподілено поштучно |
| `validateShipment(s)` | власний `s.validate()`; на складі достатньо ящиків |
| `validateReversal(r)` | власний `r.validate()`; розподіл є в журналі й ще не сторнований; для складу — залишок ще тримає його ящики (інакше став би від'ємним) |

Перевіряються **ящики**, а не вага: оператор рахує ящики, вага з них випливає, тож окрема
перевірка ваги лише ловила б шум округлення. Виняток — **частина палети** (`partOf`, рішення 12.12):
її вагу виміряно на вагах, тому частини мусять скластися в палету рівно до грама. Остання частина
(усі ящики, що лишились) важить рівно залишок палети; будь-яка інша — менше за залишок, щоб решті
ящиків лишилась вага. Так перевантаження не змінює ні чек, ні суму ваги у вантажівках.

---

### `JournalStore` (`journal_store.h`)

Інтерфейс сховища журналу між запусками: `save(Receipt | Payment | Allocation | AllocationReversal | StockShipment)` →
`false`, якщо такий UUID уже збережено (як `Journal::add`); `load()` → `Journal`. Ядро знає лише
інтерфейс; реалізація — `SqliteJournalStore` в `infra/` (див. [architecture.md](architecture.md)).

---

## 10. Ціни

### `DayPrices` і `PriceChange` (`pricing.h`)

Ціни однієї сесії як **історія змін** `{cropCode, pricePerKg, at}` у порядку запису.

- `set(crop, price, at)` — лише додає зміну (культура не порожня, ціна > 0).
- `priceAt(crop, t)` — остання зміна **не пізніше** `t`. Вирішує час, а не порядок запису:
  зміни можуть прийти пізніше через sync. При однаковому часі перемагає пізніший запис
  (виправлена описка).
- `current(crop)` = `priceAt(crop, max)`.
- `history()` — видно, коли й на скільки змінювалася ціна.

Приклад: ціну малини підняли о 16:00 з 80 до 85 грн. Зважування о 15:30 отримало 80, о 16:10 — 85.
Навіть якщо запис про зміну дійде пізніше, `priceAt` дасть правильну відповідь.

---

## 11. Сесія

### `WorkDay` (`workday.h`)

Одна робоча сесія: відкривається ~в обід, може тривати до ранку, називається датою відкриття.
Постачальники і борги — спільні (в журналі); **ціни, вантажівки і відкриті чеки — належать сесії**.

**Стан:** `id` (зараз UUIDv7; за рішенням 28.10 стане UUIDv5(точка, дата відкриття) — сесія спільна для точки,
на дату одна, тож два термінали, що відкрили її офлайн, отримають той самий id; з'явиться разом із sync), `date`
(передається ззовні — ядро не знає часового поясу), `openedAt/By`, `closedAt/By`, `prices`, `trucks`,
`openReceipts`, `amendments`.

**Відновлення зі сховища:** `WorkDay::restore(WorkDayRecord)` — сесія рівно така, якою її записали
(правила, що до неї привели, повторно не перевіряються). `invalid_argument` лише для стану, в якому сесія
бути не може: нульовий id, закрита наполовину (`closedAt` без `closedBy`), закрита з відкритими чеками.

**Ціни й вантажівки відкритої сесії** (після закриття — `logic_error`):

| Метод | Що робить |
|---|---|
| `setPrice(crop, price, at)` | нова денна ціна |
| `addTruck(plate, boxLimit, details)` | нова вантажівка |
| `repeatTruck(earlier)` | «повторити вантажівку з учора»: той самий номер, ліміт, деталі — **новий id**, порожня |
| `adoptTruck(carriedOver)` | прийняти перенесену вантажівку: **той самий id**, тож завантаження зберігається |
| `departTruck(id)` / `carryOverTruck(id)` | рішення щодо вантажівки |
| `resumeTruck(id)` | скасувати рішення (місклік): вантажівка знову `Loading` і знову чекає рішення перед закриттям. Лише в відкритій сесії (`logic_error`); закриту — поправкою, пізніше |

**Відкриті чеки:**

| Метод | Що робить |
|---|---|
| `findReceipt(id)`, `mentionsCrop(crop)` | відкритий чек за id; чи згадують культуру відкриті чеки |
| `openReceipt(supplier)` | повертає відкритий чек постачальника або створює новий — у постачальника не більше одного |
| `validateChangeSupplier(id, supplier, supplierName)` / `changeSupplier(id, supplier)` | виправити постачальника відкритого чека (1a): інший постачальник і без власного відкритого чека; у журналі ще нічого — чек просто виправляється, як на папері його переписують |
| `validateDiscardReceipt(id)` / `discardReceipt(id)` | викинути чек без жодної живої палети (порожній або все анульовано): такий не закривається й не дав би закрити сесію. Записи анульованих палет, що були у вантажівці, лишаються в журналі, але «Історія» вже не знає їхнього постачальника |
| `addWeighing(id, w, at)` | якщо ціна `DayPrice` — підставляє `prices.priceAt(crop, at)`; ручну не чіпає; без денної ціни рядок лишається без ціни (для опту норм, роздрібний не закриється) |
| `validateCancel(id, i, journal)` | `journal.validateCancel` + вантажівка, куди пішла палета, ще завантажується (поїхала — ягоду не повернеш) |
| `cancelWeighing(id, i, journal, by)` | анулює рядок і повертає `vector<AllocationReversal>` — сторно кожного розподілу палети (усіх частин); викликач кладе їх у журнал разом зі збереженням сесії (`[[nodiscard]]`, щоб не загубити). `validateCancel` не пускає, якщо хоч одна частина у вантажівці, що вже не завантажується |
| `nextDestination(id, crop, target, journal)` | куди піде наступна палета культури: туди, куди пішла остання *розподілена* палета цієї культури **в цьому чеку**; якщо її вантажівка вже не завантажується — в `target`; `nullopt`, якщо нікуди |
| `validateTakeOff(recordId, journal)` | **зняти** (рішення 12.12): запис (розподіл чи відвантаження) є й ще не знятий (`Journal::validateReversal`), лежить у вантажівці цієї сесії, що ще завантажується, або на складі |
| `takeOff(recordId, journal, by, reason)` | повертає `AllocationReversal` з причиною; палета знову «підвішена», відвантаження — назад на склад. `WorkDay` не змінюється — у журнал кладе викликач |
| `validateMove(recordId, to, journal)` | **перемістити**: `validateTakeOff` + інше місце; вантажівка цієї сесії, що завантажується, або склад; відвантаження — лише у вантажівку. Ліміт ящиків не перевіряється, як і при будь-якому розподілі: переповнення видно, не забороняється |
| `move(recordId, to, journal, by, reason)` | `Move {takenOff, loaded}` — зняття + новий запис з тим самим вантажем і № палети (`variant<Allocation, StockShipment>`); обидва в журнал однією транзакцією кладе викликач. В «Історії» — два рядки: знятий закреслений і новий |
| `validateSplit(recordId, part, to, journal)` | **розділити**: `validateTakeOff`; `PartOnScale {boxes, gross, tarePerBox}` — частина, зважена окремо (`net()` = показ − ящики × тара): ящиків більше нуля й менше, ніж у записі (усі — це «перемістити»), нетто більше нуля й менше ваги запису; `to` — як у `validateMove`, `nullopt` — частину знімають |
| `split(recordId, part, to, journal, by, reason)` | `Split {takenOff, rest, part}`: зняття, решта на тому ж місці (запис − частина — тож сума частин дорівнює вазі з чека, усушку не рахуємо) і частина в `to` (`nullopt`, якщо знята: палета частково «підвішена», відвантаження частково на складі). № палети зберігається. Класти в журнал у цьому порядку — кожен запис проходить перевірки палети |
| `autoAllocation(id, i, target, journal, by)` | розподіл щойно зваженої палети в `nextDestination`; `nullopt` — палета «підвішена»: нікуди, або у вантажівці не вистачає місця на всі її ящики (у іншу вантажівку не перекидається — це вирішує оператор на «Розподілі») |
| `closeReceipt(id, settlement)` | повертає `Receipt` і прибирає чек зі списку; у журнал кладе викликач («Видати чек» — `HandedOver`) |
| `validatePay(id, prices, at)` | «Оплатити»: культура чека без додатної ціни в `prices` (`CropPrice {cropCode, pricePerKg}`), далі `validateClose(OnSite)` |
| `payReceipt(id, prices, method, by, at)` | одна ціна на культуру (дорівнює денній на `at` → `DayPrice`, інакше `Manual`), закриває як роздріб і повертає `PaidReceipt {receipt, payment}` — виплата всієї суми одразу; обидва в журнал кладе викликач |

**Закриття сесії:**

- `validateClose(supplierName = {})` — список причин: кожен відкритий чек («Чек Шевченко Тарас ще відкритий: закрийте
  його»; ядро знає постачальників лише за номером, тож ім'я дає функція `supplierName`, без неї — «#42») і кожна
  вантажівка у стані `Loading` («закрийте її або перенесіть у наступну сесію»).
- `close(at, by)` — лише коли причин немає.
- `trucksForNextSession()` — вантажівки, перенесені в наступну сесію.

**Поправки в закритій сесії.** `setPrice`, `addTruck`, `departTruck`, `carryOverTruck` мають
перевантаження з `Amendment {by, at, reason}`. Вони дозволені й після закриття, але вимагають
оператора і непорожню причину, а сама зміна логується в `amendments()` як
`AmendmentRecord {amendment, change}` (текст зміни пише `WorkDay`). Невдала зміна не логується.
Реалізовано через приватний шаблон `amend(amendment, description, lambda)`.

---

### `SessionSummary` (`session_summary.h`)

Підсумок робочого дня для екрана «Сесія»; будується з `WorkDay` і `Journal` (знімок — після змін будується новий).
Рахує записи, що **називають сесію** (`receiptsOf`/`paymentsOf`), плюс відкриті чеки дня — ягода вже на точці.
Анульовані рядки не рахуються.

| Метод | Що |
|---|---|
| `received()`, `byCrop()` | прийнято всього і за культурами (`CropTotal`), найважча культура першою |
| `inTrucks()`, `inWarehouse()`, `waiting()` | де ящики дня: у вантажівках, на складі, ще ніде (`received − розміщене`) |
| `closedReceipts()`, `openReceipts()` | скільки чеків закрито і ще відкрито |
| `paidCash()`, `paidTransfer()`, `paid()` | видано з каси за день — включно зі старими боргами, бо це гроші, що пішли сьогодні |

Приватний шаблон `count<WeighedReceipt R>` рахує і `Receipt`, і `OpenReceipt` (той самий концепт, що в `Allocation`).

### `LoadingHistory` (`loading_history.h`)

Що робочий день завантажив і звідки — для екрана «Історія». Будується з `WorkDay` і `Journal`, як `SessionSummary`
(знімок). Кожен рядок — `LoadingEntry`: час, куди (`Destination`), культура, `cargo`, чек і постачальник
(`nullopt` — зі складу), № палети (`weighingIndex`; `nullopt` — ящиками з культури), хто вантажив (`by`), коли й хто
зняв (`reversedAt`, `reversedBy`, `reversalReason` — такий рядок лишається, щоб помилку було видно; і для відвантажень
зі складу). Від старих до нових.

| Метод | Що |
|---|---|
| `entries()` | усе: у вантажівки дня, на склад і зі складу |
| `intoTruck(id)` | у одну вантажівку дня; для вантажівки іншого дня — порожньо |
| `intoTrucks()` | у всі вантажівки дня |
| `warehouse()` | на склад з чеків дня і зі складу у вантажівки дня |

Правила відбору:

- **Вантажівка — за весь рейс.** Перенесена з учора вантажівка показує й учорашні палети: вони поїдуть разом з нею.
- **Склад — лише свій день.** Прихід — розподіли з чеків, чий `sessionId` — цей день; відвантаження — у вантажівки дня,
  а в закритого дня — лише зроблені до закриття (перенесена вантажівка належить обом дням, а `StockShipment` не знає сесії).
- **Постачальник** шукається серед закритих чеків журналу, відкритих чеків дня і, для архівного дня, відкритих чеків
  поточної сесії (`otherOpenReceipts`) — інакше палета, покладена сьогодні в перенесену з учора вантажівку, лишилася б без
  постачальника в учорашній історії.

### `SessionStore` (`session_store.h`)

Інтерфейс сховища сесій: `save(WorkDay)` перезаписує збережений стан сесії (викликається після кожної
зміни — перезапуск нічого не губить, навіть незакритий чек); `current()` — відкрита сесія (продовжити
після перезапуску); `lastClosed()` — остання закрита, її вантажівки повторюють або приймають перенесені;
`closedSessions()` — архів як `ClosedSessionInfo {id, date, openedAt, closedAt}`, новіші першими (без вантажівок і цін —
для вибору дня); `find(id)` — будь-яка сесія, відкрита чи закрита. Реалізація — `SqliteSessionStore` в `infra/`.

### `Repository<T>` (`repository.h`)

Шаблонний інтерфейс сховища довідників: `save(record)` — додати або замінити запис із тим самим id
(довідники належать серверу, він надсилає новішу версію цілком), `remove(record)` — видалити запис з тим самим id,
`all()` — усі записи за id (культури,
що не мають номера, — у порядку додавання). `Repository<Supplier>`, `Repository<Operator>` і `Repository<Crop>` —
різні типи з одного шаблону (статичний поліморфізм),
а всередині кожного — віртуальні методи (динамічний: ядро не знає про SQLite). Реалізація — `SqliteRepository<T>` в `infra/`.

---

## 12. Ваги

### 12.1 `IScaleDriver` та `SimulatedScaleDriver` (`scale.h`)

Інтерфейс джерела показів: `name`, `open`, `close`, `isOpen`, `read() → optional<ScaleReading>`.
**Стабільність вирішує драйвер**: справжній індикатор повідомляє її сам, симулятор — через `StabilityDetector`.
Ядро знає лише інтерфейс; реальний драйвер — `SerialScaleDriver` в `infra/` (ціль `wms_serial`, Qt SerialPort).

Ваги на пункті — ВН-2000-4 з індикатором ІЕ-04 (Max 2000 кг, Min 10 кг, фактичний крок 200 г), RS-232,
протокол 1 — ваги самі шлють показ ~10 разів на секунду ([hardware/scale-ie04.md](hardware/scale-ie04.md)). Індикатор сам повідомляє, що вага
стабільна, і показує лампи НУЛЬ/ТАРА, тож показ — це не лише `Weight`, а `ScaleReading`
(вага + `stable`/`zero`/`tare`).

`SimulatedScaleDriver` програє заданий сценарій показів і далі повторює останній —
для демо і тестів без фізичних ваг. `setScript(...)` задає новий сценарій. Індикатора в нього нема,
тож стабільність рахує власний `StabilityDetector` (3 однакові покази поспіль; `close()` його скидає),
`zero` — вага 0, тари не буває.

### 12.2 Кадри ІЕ-04 (`ie04.h`)

Чистий C++ без Qt: драйвер в `infra/` лише передає сюди байти з порту. Тести — на кадрах зі справжнього
запису (`tests/data/ie04_protocol1_capture.bin`).

- `parseIe04Frame(frame) → optional<ScaleReading>` — рівно 10 байтів `<`, адреса, 6 розрядів табло, статус, `>`.
  Розряди вирівняні праворуч (пробіли, необов'язковий `-`, цифри), коми в них нема — кількість знаків після
  коми в бітах 0–1 статусу, тож вага — цілі грами: `цифри × 10^(3 − знаків)`. Від'ємна, якщо є `-` на табло
  **або** біт 0x20: біля нуля вони на один кадр розходяться. `zero` — лампа «НУЛЬ», тобто брутто біля нуля,
  а не «на табло 0» (з тарою табло −65,6 при світлій лампі). Нечислове табло (помилки, порожнє) — `nullopt`.
- `Ie04FrameReader::push(chunk)` — шматки з порту довільної довжини: на початку може бути сміття (порт
  відкрито посеред кадру), у кінці — обрізаний кадр. Повертає показ **останнього** повного кадру (старіші
  не потрібні — важить лише поточний стан ваг), недочитаний хвіст (≤ 9 байтів) тримає до наступного шматка.
  Кадр шукається з кінця: `>`, а за 9 байтів перед ним `<`. Байт статусу сам може дорівнювати `>`,
  тож `>` без пари пропускається. Буфер не росте на безкінечному смітті.

### 12.3 `StabilityDetector`

Вага «стабільна», коли останні `windowSize` показів лежать у межах `tolerance` один від одного.
`stableWeight()` — округлене середнє вікна, лише коли стабільно; `lastReading()` — останній показ.

Навіщо: інакше оператор міг би «зловити» вигідне коливання ваги. Промислові ваги мають крок
200 або 500 г, тож усталена вага повторюється точно — у терміналі налаштовано
**3 однакові покази поспіль** (tolerance = 0) при опитуванні 4 рази на секунду.
Детектор живе всередині `SimulatedScaleDriver`: для справжніх ваг стабільність — біт індикатора
(рішення 28.10), він фільтрує коливання сам (параметр F0).
Нестабільну вагу оператор може підтвердити окремою кнопкою (похибка в один крок некритична).

---

## 13. Утиліти тексту

`text.h`: `foldCase(utf8)` — нижній регістр для ASCII і української кирилиці в UTF-8 (без
залежності від локалі); `squeezeSpaces(text)` — обрізає краї й зводить кожну послідовність пробілів
до одного (назви, набрані вручну, зберігаються й порівнюються в одній формі);
`containsIgnoreCase(haystack, needle)` — пошук підрядка без урахування регістру.
Використовуються в `Supplier::matches`, `validateNewSupplier`, `validateNewCrop`, `cropCodeFor`.

---

## 14. Наскрізні сценарії

### 14.1 Роздрібний постачальник, розрахунок на місці

```cpp
WorkDay day{2026y/9/26, now, /*operator*/ 1};
day.setPrice("raspberry", hryvnias(85), now);

const Uuid id = day.openReceipt(42).id();
day.addWeighing(id, {.cropCode = "raspberry", .gross = kilograms(12), .boxCount = 4,
                     .tarePerBox = grams(350), .palletTare = {}}, now);
// нетто = 12 000 − 4×350 = 10 600 г; сума = 10.6 × 85 = 901.00 грн

Journal journal;
PaidReceipt paid = day.payReceipt(id, {{.cropCode = "raspberry", .pricePerKg = hryvnias(85)}},
                                  PaymentMethod::Cash, /*operator*/ 1, now);
journal.add(std::move(paid.receipt));   // борг +901.00
journal.add(std::move(paid.payment));   // виплата −901.00
journal.balanceOf(42);                  // 0
```

### 14.2 Великий постачальник: палета у вантажівку ще під час розвантаження

```cpp
const Truck& truck = day.addTruck("BI1234AA", 1200);
const Uuid big = day.openReceipt(77).id();
day.addWeighing(big, pallet, now);                        // рядок 0

const OpenReceipt& open = *day.findReceipt(big);
Allocation a = Allocation::wholeWeighing(open, 0, truck.id());
if (journal.validateAllocation(a, open).empty()) journal.add(a);
journal.loadOf(truck.id());                               // уже містить палету

// Анулювати рядок можна, поки вантажівка завантажується: cancelWeighing повертає сторно.
for (const auto& reversal : day.cancelWeighing(big, 0, journal)) journal.add(reversal);
```

### 14.3 Кінець сесії

```cpp
day.validateClose();   // ["Вантажівка BI1234AA ще завантажується: …"]
day.carryOverTruck(truck.id());
day.close(now, 1);
auto next = day.trucksForNextSession();     // завтра: tomorrow.adoptTruck(next[0])
```
