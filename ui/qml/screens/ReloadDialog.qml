import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Reloading one record of a truck (рішення 12.12): move it whole, weigh some
// boxes off on the scale and send them elsewhere, or take it off. The old record
// stays in «Історія» crossed out, with the optional reason under it.
Dialog {
    id: dialog

    // An item of Terminal.reloadRecords, and the plate it lies in.
    property var record: ({})
    property string truckTitle
    // Terminal.destinations without the truck itself; boxes from the warehouse go only into trucks.
    property var places: []
    property string mode: "move"
    // Splitting is shown against the scale as it reads now: {ok, text}.
    property var preview: ({ ok: false, text: "" })

    // A part may also go nowhere: it hangs again, or goes back to the warehouse.
    readonly property var targets: mode === "part"
        ? places.concat([{ destinationId: "", title: record.fromWarehouse ? qsTr("Назад на склад")
                                                                         : qsTr("Нікуди — чекатиме розподілу") }])
        : places

    function ask(item, title, others) {
        record = item
        truckTitle = title
        places = others.filter(p => !(item.fromWarehouse && p.warehouse))
        mode = "move"
        moveChoice.checked = true
        boxes.clear()
        tare.text = item.tare
        reason.clear()
        error.text = ""
        refreshPreview()
        open()
    }

    function refreshPreview() {
        // Nothing to say before the operator has counted the boxes.
        preview = mode === "part" && boxes.text !== ""
                  ? Terminal.splitPreview(record.recordId ?? "", boxes.text, tare.text) : { ok: false, text: "" }
    }

    function run() {
        const target = place.currentIndex >= 0 && place.currentIndex < targets.length
                       ? targets[place.currentIndex].destinationId : ""
        if (mode === "off")
            return Terminal.takeOffRecord(record.recordId, reason.text)
        if (mode === "part")
            return Terminal.splitRecord(record.recordId, boxes.text, tare.text, target, reason.text)
        return Terminal.moveRecord(record.recordId, target, reason.text)
    }

    anchors.centerIn: parent
    width: 460
    modal: true
    title: record.pallet && record.pallet !== "—" ? qsTr("Палета %1 у %2").arg(record.pallet).arg(truckTitle)
                                                  : qsTr("Ящики у %1").arg(truckTitle)

    onModeChanged: refreshPreview()

    // A reading changes many times a second while the boxes settle.
    Connections {
        target: Terminal.scales
        enabled: dialog.visible && dialog.mode === "part"
        function onReadingChanged() { dialog.refreshPreview() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacingS

        CaptionLabel {
            text: qsTr("%1 · %2 · %3 ящ., %4 кг · %5 %6").arg(dialog.record.from).arg(dialog.record.crop)
                  .arg(dialog.record.boxes).arg(dialog.record.kg).arg(dialog.record.time).arg(dialog.record.by)
            elide: Text.ElideRight
        }

        RowLayout {
            spacing: Theme.spacingS
            Layout.topMargin: Theme.spacingXs

            RadioButton {
                id: moveChoice
                text: qsTr("Перемістити")
                onToggled: if (checked) dialog.mode = "move"
            }
            RadioButton {
                text: qsTr("Частину — на вагах")
                onToggled: if (checked) dialog.mode = "part"
            }
            RadioButton {
                text: qsTr("Зняти")
                onToggled: if (checked) dialog.mode = "off"
            }
        }

        FieldCaption {
            visible: dialog.mode !== "off"
            caption: dialog.mode === "part" ? qsTr("Куди частину") : qsTr("Куди")
        }
        ComboBox {
            id: place
            visible: dialog.mode !== "off"
            model: dialog.targets
            textRole: "title"
            Layout.fillWidth: true
        }

        // Only the scale gives the weight of a part: the rest is the record minus it.
        GridLayout {
            visible: dialog.mode === "part"
            columns: 2
            columnSpacing: Theme.spacingM
            rowSpacing: Theme.spacingXs
            Layout.fillWidth: true

            FieldCaption { caption: qsTr("Ящиків на вагах") }
            FieldCaption { caption: qsTr("Тара ящика, кг") }
            TextField {
                id: boxes
                inputMethodHints: Qt.ImhDigitsOnly
                validator: IntValidator { bottom: 1 }
                Layout.fillWidth: true
                onTextChanged: dialog.refreshPreview()
            }
            TextField {
                id: tare
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                Layout.fillWidth: true
                onTextChanged: dialog.refreshPreview()
            }
        }
        Label {
            visible: dialog.mode === "part"
            text: qsTr("На вагах: %1 кг%2").arg(Terminal.scales.display || "—")
                  .arg(Terminal.scales.stable ? "" : qsTr(" · нестабільно"))
            font.weight: Font.DemiBold
        }
        Label {
            visible: dialog.mode === "part" && dialog.preview.text !== ""
            text: dialog.preview.text
            color: dialog.preview.ok ? Theme.textMuted : Theme.warn
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        CaptionLabel {
            visible: dialog.mode === "off"
            text: dialog.record.fromWarehouse ? qsTr("Ящики повернуться на склад.")
                                              : qsTr("Палета знову чекатиме розподілу на цьому екрані.")
            wrapMode: Text.WordWrap
        }

        FieldCaption {
            caption: qsTr("Причина")
            hint: qsTr("необов'язково")
            Layout.topMargin: Theme.spacingXs
        }
        TextField {
            id: reason
            placeholderText: qsTr("напр. місклік, добрати іншу вантажівку")
            Layout.fillWidth: true
        }

        ErrorLabel { id: error }
    }

    footer: ConfirmButtons {
        acceptText: dialog.mode === "part" ? qsTr("Розділити")
                    : dialog.mode === "off" ? qsTr("Зняти") : qsTr("Перемістити")
        acceptEnabled: dialog.mode !== "part" || dialog.preview.ok
    }

    onAccepted: {
        const problem = run()
        if (problem !== "") {
            error.text = problem
            open()
        }
    }
}
