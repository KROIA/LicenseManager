## 
## This file creates a new target exe with the given parameters
## Override any settings if needed.
## If any setting is not overriden, the default value from the library will be used.
##

## USER_SECTION_START 1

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
include(dependencies/AppSettings.cmake)
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/store")

# The server scripts of server/cloudflare are embedded as the Qt resource :/server (extracted at run time by ServerAdmin).
# Only what the scripts read: no node_modules, tests, instances, .wrangler, .dev.vars or .env files.
set(SERVER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../server/cloudflare")
file(GLOB_RECURSE SERVER_SRC_FILES CONFIGURE_DEPENDS RELATIVE "${SERVER_SRC}" "${SERVER_SRC}/src/*.js")
set(SERVER_FILES scripts/instance.mjs scripts/license.mjs scripts/setup.mjs scripts/backup.mjs package.json package-lock.json schema.sql wrangler.toml ${SERVER_SRC_FILES})
set(SERVER_QRC_TEXT "<RCC><qresource prefix=\"/server\">\n")
foreach(F ${SERVER_FILES})
    string(APPEND SERVER_QRC_TEXT "<file alias=\"${F}\">${SERVER_SRC}/${F}</file>\n")
endforeach()
string(APPEND SERVER_QRC_TEXT "</qresource></RCC>\n")
set(SERVER_QRC "${CMAKE_CURRENT_BINARY_DIR}/server_scripts.qrc")
set(SERVER_QRC_OLD "")
if(EXISTS "${SERVER_QRC}")
    file(READ "${SERVER_QRC}" SERVER_QRC_OLD)
endif()
if(NOT SERVER_QRC_OLD STREQUAL SERVER_QRC_TEXT)
    file(WRITE "${SERVER_QRC}" "${SERVER_QRC_TEXT}")
endif()
list(APPEND ADDITONAL_SOURCES "${SERVER_QRC}")
## USER_SECTION_END

list(APPEND ADDITIONAL_LIBRARIES ) 

## USER_SECTION_START 4
list(APPEND ADDITIONAL_LIBRARIES AppSettings_static) 
## USER_SECTION_END

## Do not change the first 2 parameters             
##             Do not change      Do not change      
##                 V                  V
exampleMaster(${LIBRARY_NAME} ${LIB_PROFILE_DEFINE} ${QT_ENABLE} ${QT_DEPLOY} "${QT_MODULES}" "${ADDITONAL_SOURCES}" "${ADDITIONAL_LIBRARIES}" "${INSTALL_BIN_PATH}")

## USER_SECTION_START 5

## USER_SECTION_END