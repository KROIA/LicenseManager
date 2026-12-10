## 
## This file creates a new target exe with the given parameters
## Override any settings if needed.
## If any setting is not overriden, the default value from the library will be used.
##

## USER_SECTION_START 1
if(MSVC)
    add_compile_options(/bigobj)   # all tests and the tool's widgets are one translation unit (main.cpp includes tests.h)
endif()

## USER_SECTION_END

## Override the QT_MODULES if you want to use other modules. 
#[[
set(QT_MODULES
    Core
    Widgets
    Gui
)
]]#


## USER_SECTION_START 2
# GUI tests (LM-35): the tool's widgets are compiled into this test and driven by the UnitTest GUI layer.
set(QT_MODULES
    Core
    Widgets
    Gui
)

## USER_SECTION_END

## Enable/disable QT
#set(QT_ENABLE ON)  

## Enable/disable QT deployment. If enabled, windeployqt will be called on the target
#set(QT_DEPLOY ON)    

## Set the target icon resource file
set(APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/AppIcon.rc")  # Set the icon for the application
list(APPEND ADDITONAL_SOURCES ${APP_ICON})               

## USER_SECTION_START 3
set(LICENSE_TOOL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/LicenseManagerTool")
file(GLOB LICENSE_TOOL_UI_SOURCES CONFIGURE_DEPENDS "${LICENSE_TOOL_DIR}/src/*.cpp" "${LICENSE_TOOL_DIR}/inc/*.h")
list(FILTER LICENSE_TOOL_UI_SOURCES EXCLUDE REGEX "/src/(main|Screenshots)\\.cpp$")
list(APPEND ADDITONAL_SOURCES ${LICENSE_TOOL_UI_SOURCES})
include_directories("${LICENSE_TOOL_DIR}/inc")
# The UnitTest GUI layer (synthetic input only, see tests/TST_Gui*.h).
include_directories("${UnitTest_SOURCE_DIR}/core/inc/gui")
list(APPEND ADDITONAL_SOURCES "${UnitTest_SOURCE_DIR}/core/src/gui/UnitTest_Gui.cpp")
add_definitions(-DUNITTEST_GUI_ENABLED)
# The logic of the license tool (no widgets) lives in examples/LicenseManagerTool/store and is
# compiled into this test as well, so it is tested without the UI.
set(LICENSE_TOOL_STORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/LicenseManagerTool/store")
file(GLOB LICENSE_TOOL_STORE_SOURCES CONFIGURE_DEPENDS "${LICENSE_TOOL_STORE_DIR}/*.cpp" "${LICENSE_TOOL_STORE_DIR}/*.h")
list(APPEND ADDITONAL_SOURCES ${LICENSE_TOOL_STORE_SOURCES})
include_directories("${LICENSE_TOOL_STORE_DIR}")
## USER_SECTION_END

## A unittest target will use an additional library
list(APPEND ADDITIONAL_LIBRARIES UnitTest_static) 

## USER_SECTION_START 4
list(APPEND ADDITIONAL_LIBRARIES AppSettings_static)

## USER_SECTION_END

## Do not change the first 2 parameters             
##             Do not change      Do not change      
##                 V                  V
exampleMaster(${LIBRARY_NAME} ${LIB_PROFILE_DEFINE} ${QT_ENABLE} ${QT_DEPLOY} "${QT_MODULES}" "${ADDITONAL_SOURCES}" "${ADDITIONAL_LIBRARIES}" "${INSTALL_BIN_PATH}")

## USER_SECTION_START 5
## USER_SECTION_END