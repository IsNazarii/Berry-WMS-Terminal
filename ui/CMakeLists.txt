# QML screens and thin Qt adapters over the core. No business rules here.
add_subdirectory(style)

qt_add_library(wms_ui STATIC)
qt_add_qml_module(wms_ui
    URI BerryWms.Ui
    SOURCES
        src/terminal.h
        src/terminal.cpp
        src/terminal_history.cpp
        src/terminal_reload.cpp
        src/supplier_list_model.h
        src/supplier_list_model.cpp
        src/scale_monitor.h
        src/scale_monitor.cpp
        src/display_format.h
        src/display_format.cpp
    QML_FILES
        qml/Main.qml
        qml/AppBar.qml
        qml/BrandMark.qml
        qml/screens/LoginScreen.qml
        qml/screens/SessionScreen.qml
        qml/screens/ReceivingScreen.qml
        qml/screens/SupplierPicker.qml
        qml/screens/SectionCaption.qml
        qml/screens/FieldCaption.qml
        qml/screens/ColumnHeader.qml
        qml/screens/NoSessionNotice.qml
        qml/screens/EmptyState.qml
        qml/screens/AllocationScreen.qml
        qml/screens/ReloadDialog.qml
        qml/screens/WarehouseScreen.qml
        qml/screens/CashScreen.qml
        qml/screens/HistoryScreen.qml
        qml/screens/CaptionLabel.qml
        qml/screens/PanelHeader.qml
        qml/screens/ListRow.qml
        qml/screens/DataTable.qml
        qml/screens/TableHeader.qml
        qml/screens/TableRow.qml
        qml/screens/ErrorLabel.qml
        qml/screens/TargetBanner.qml
        qml/screens/DestinationCard.qml
        qml/screens/ListPlaceholder.qml
        qml/screens/ConfirmButtons.qml
        qml/screens/ReceiptListRow.qml
        qml/screens/Avatar.qml
    # Screens use Theme; at run time the controls themselves come from the style.
    IMPORTS BerryWms.Style
)

# QML is precompiled to bytecode only, not to C++: the C++ (AOT) code calls Qt's private API, which
# would tie the packages to the exact Qt they were built with. Bytecode keeps them working on any
# newer Qt; a UI this size gains nothing visible from AOT. The style module does the same.
set_target_properties(wms_ui PROPERTIES QT_QMLCACHEGEN_ARGUMENTS "--only-bytecode")

# The generated QML type registration includes headers by bare name.
target_include_directories(wms_ui PUBLIC src)
target_link_libraries(wms_ui PUBLIC Qt6::Quick Qt6::QuickControls2 wms_core wms_infra wms_serial wms_print wms_style)
target_compile_options(wms_ui PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
