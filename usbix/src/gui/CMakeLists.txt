find_package(Qt6 REQUIRED COMPONENTS Widgets)
set(CMAKE_AUTOMOC ON)

set(GUI_SOURCES main.cpp mainwindow.cpp mainwindow.h runner.cpp runner.h)
set(ICON_PNG ${CMAKE_CURRENT_SOURCE_DIR}/../../assets/usbix-256.png)

if(APPLE)
  set(ICNS ${CMAKE_CURRENT_SOURCE_DIR}/../../assets/usbix.icns)
  set_source_files_properties(${ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(usbix MACOSX_BUNDLE ${GUI_SOURCES} ${ICNS})
  set_target_properties(usbix PROPERTIES
    OUTPUT_NAME Usbix
    MACOSX_BUNDLE_BUNDLE_NAME Usbix
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.mrtsrt31.usbix
    MACOSX_BUNDLE_ICON_FILE usbix.icns
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_COPYRIGHT "GPLv3 - Rufus tabanlı")
  # Ship the CLI and Rufus' boot resources inside the bundle
  add_custom_command(TARGET usbix POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:usbix-cli> $<TARGET_BUNDLE_CONTENT_DIR:usbix>/MacOS/usbix-cli
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:usbix>/Resources/res/grub2 $<TARGET_BUNDLE_CONTENT_DIR:usbix>/Resources/res/uefi
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/../res/grub2/core.img $<TARGET_BUNDLE_CONTENT_DIR:usbix>/Resources/res/grub2/
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/../res/uefi/uefi-ntfs.img $<TARGET_BUNDLE_CONTENT_DIR:usbix>/Resources/res/uefi/
    COMMAND ${CMAKE_COMMAND} -E copy ${ICON_PNG} $<TARGET_BUNDLE_CONTENT_DIR:usbix>/Resources/usbix.png)
  add_dependencies(usbix usbix-cli)
else()
  add_executable(usbix ${GUI_SOURCES})
  install(TARGETS usbix RUNTIME DESTINATION bin)
  install(FILES ${CMAKE_SOURCE_DIR}/packaging/usbix.desktop DESTINATION share/applications)
  install(FILES ${ICON_PNG} DESTINATION share/icons/hicolor/256x256/apps RENAME usbix.png)
  install(FILES ${CMAKE_SOURCE_DIR}/../res/grub2/core.img DESTINATION share/usbix/res/grub2)
  install(FILES ${CMAKE_SOURCE_DIR}/../res/uefi/uefi-ntfs.img DESTINATION share/usbix/res/uefi)
endif()

target_compile_definitions(usbix PRIVATE USBIX_ICON_PNG="${ICON_PNG}")
target_link_libraries(usbix PRIVATE usbixcore Qt6::Widgets)
