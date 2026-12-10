## description: OpenSSL 3.x / 4.x — used directly for RSA sign/verify (EVP API).
## No longer piggy-backs on Qt5's bundled 1.1.x runtime.
##
## Search order for the install root (first hit wins):
##   1. -DOPENSSL_ROOT_DIR=... on the CMake command line
##   2. Qt's bundled OpenSSL v3 (installed via the Qt Maintenance Tool)
##   3. The Shining Light "Win64 OpenSSL v3.x" package under Program Files
##   4. System defaults (Linux/macOS)
##
## Only libcrypto is used (no TLS). By default (LICENSE_MANAGER_OPENSSL_STATIC=ON)
## a STATIC libcrypto is looked up first (Shining Light "Win64 OpenSSL" full
## package: lib/VC/x64/{MD,MDd,MT,MTd}/libcrypto_static.lib), so an attacker
## cannot bypass the signature check by swapping libcrypto-*.dll. If none is
## found the build falls back to the DLL import library and warns.
option(LICENSE_MANAGER_OPENSSL_STATIC "Link OpenSSL libcrypto statically (prevents DLL-swap bypass of the signature check)" ON)

function(dep LIBRARY_MACRO_NAME SHARED_LIB STATIC_LIB STATIC_PROFILE_LIB INCLUDE_PATHS)
    set(LIB_NAME OpenSSL)
    set(LIB_MACRO_NAME OPEN_SSL)

    # A root given by the user is the only place searched for a static library.
    set(_OPENSSL_ROOT_FROM_USER FALSE)
    if(DEFINED OPENSSL_ROOT_DIR)
        set(_OPENSSL_ROOT_FROM_USER TRUE)
    endif()

    if(WIN32 AND NOT DEFINED OPENSSL_ROOT_DIR)
        set(_OPENSSL_CANDIDATE_ROOTS
            "C:/Qt/Tools/OpenSSLv3/Win_x64"
            "C:/Program Files/OpenSSL-Win64"
            "C:/Program Files/OpenSSL-Win64-v3"
            "C:/OpenSSL-Win64"
            "C:/OpenSSL"
        )
        foreach(_root ${_OPENSSL_CANDIDATE_ROOTS})
            if(EXISTS "${_root}/include/openssl/opensslv.h")
                set(OPENSSL_ROOT_DIR "${_root}")
                break()
            endif()
        endforeach()
    endif()

    # --- Static libcrypto (preferred on Windows) -----------------------------
    set(_OPENSSL_STATIC_FOUND FALSE)
    # Only for x64 builds (the lib/VC/x64 layout) and only if no OpenSSL::Crypto target
    # exists yet (it would be the DLL import library and must stay on the dynamic path).
    if(WIN32 AND LICENSE_MANAGER_OPENSSL_STATIC AND CMAKE_SIZEOF_VOID_P EQUAL 8
       AND NOT CMAKE_GENERATOR_PLATFORM MATCHES "^(ARM64|arm64)"
       AND NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64"
       AND NOT TARGET OpenSSL::Crypto)
        if(_OPENSSL_ROOT_FROM_USER)
            set(_static_roots "${OPENSSL_ROOT_DIR}")
        else()
            set(_static_roots
                "C:/Program Files/OpenSSL-Win64"
                "C:/Program Files/OpenSSL-Win64-v3"
                "C:/OpenSSL-Win64"
                "C:/OpenSSL")
        endif()
        # Runtime flavour must match the one the library is compiled with.
        if(CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "^MultiThreaded" AND NOT CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
            set(_rt MT)
        else()
            set(_rt MD)
        endif()
        foreach(_root ${_static_roots})
            # Require OpenSSL >= 3 headers for the static library as well.
            set(_ossl_major 0)
            set(_ossl_line "")
            if(EXISTS "${_root}/include/openssl/opensslv.h")
                file(STRINGS "${_root}/include/openssl/opensslv.h" _ossl_line
                     REGEX "^#[ ]*define[ ]+OPENSSL_VERSION_MAJOR[ ]+[0-9]+")
                if(_ossl_line MATCHES "OPENSSL_VERSION_MAJOR[ ]+([0-9]+)")
                    set(_ossl_major ${CMAKE_MATCH_1})
                endif()
            endif()
            if(_ossl_major GREATER_EQUAL 3
               AND EXISTS "${_root}/lib/VC/x64/${_rt}/libcrypto_static.lib"
               AND EXISTS "${_root}/lib/VC/x64/${_rt}d/libcrypto_static.lib")
                set(OPENSSL_ROOT_DIR "${_root}")
                set(OPENSSL_INCLUDE_DIR "${_root}/include")
                add_library(OpenSSL::Crypto STATIC IMPORTED)
                set_target_properties(OpenSSL::Crypto PROPERTIES
                    INTERFACE_INCLUDE_DIRECTORIES "${_root}/include"
                    INTERFACE_LINK_LIBRARIES "ws2_32;crypt32;advapi32;user32"
                    IMPORTED_CONFIGURATIONS "RELEASE;DEBUG"
                    IMPORTED_LOCATION_RELEASE "${_root}/lib/VC/x64/${_rt}/libcrypto_static.lib"
                    IMPORTED_LOCATION_DEBUG   "${_root}/lib/VC/x64/${_rt}d/libcrypto_static.lib"
                    MAP_IMPORTED_CONFIG_RELWITHDEBINFO RELEASE
                    MAP_IMPORTED_CONFIG_MINSIZEREL RELEASE)
                set(_OPENSSL_STATIC_FOUND TRUE)
                message(STATUS "Found static OpenSSL libcrypto in ${_root} (runtime ${_rt})")
                break()
            endif()
        endforeach()
    endif()

    if(NOT _OPENSSL_STATIC_FOUND)
        # Require 3.0 or newer. This also accepts any future 4.x release.
        find_package(${LIB_NAME} 3.0 REQUIRED COMPONENTS Crypto)

        message(STATUS "Found OpenSSL ${OPENSSL_VERSION}")
        message(STATUS "  root:        ${OPENSSL_ROOT_DIR}")
        message(STATUS "  include dir: ${OPENSSL_INCLUDE_DIR}")
        message(STATUS "  crypto lib:  ${OPENSSL_CRYPTO_LIBRARY}")

        if(WIN32 AND LICENSE_MANAGER_OPENSSL_STATIC)
            message(WARNING
                "LICENSE_MANAGER_OPENSSL_STATIC is ON but no static OpenSSL libcrypto "
                "(libcrypto_static.lib) was found. This build links OpenSSL as a DLL; "
                "the license signature check can then be bypassed by replacing "
                "libcrypto-*.dll with a forged one. Install the Shining Light Win64 "
                "OpenSSL v3 full package or point OPENSSL_ROOT_DIR at your own static build.")
        endif()
    endif()

    # Propagate imported target + include dir to every build profile.
    list(APPEND DEPS_FOR_SHARED_LIB         OpenSSL::Crypto)
    list(APPEND DEPS_FOR_STATIC_LIB         OpenSSL::Crypto)
    list(APPEND DEPS_FOR_STATIC_PROFILE_LIB OpenSSL::Crypto)

    set(${LIBRARY_MACRO_NAME}  "${${LIBRARY_MACRO_NAME}};${LIB_MACRO_NAME}"        PARENT_SCOPE)
    set(${SHARED_LIB}          "${${SHARED_LIB}};${DEPS_FOR_SHARED_LIB}"           PARENT_SCOPE)
    set(${STATIC_LIB}          "${${STATIC_LIB}};${DEPS_FOR_STATIC_LIB}"           PARENT_SCOPE)
    set(${STATIC_PROFILE_LIB}  "${${STATIC_PROFILE_LIB}};${DEPS_FOR_STATIC_PROFILE_LIB}" PARENT_SCOPE)
    set(${INCLUDE_PATHS}       "${${INCLUDE_PATHS}};${OPENSSL_INCLUDE_DIR}"        PARENT_SCOPE)

    # --- Runtime DLL deployment (Windows only) ------------------------------
    # find_package returns import libraries (.lib) but not the runtime DLLs.
    # Not needed when libcrypto is linked statically.
    # Locate them next to the import libs and copy them into every build-config
    # output folder plus the install tree.
    if(WIN32 AND NOT _OPENSSL_STATIC_FOUND AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        get_filename_component(_crypto_lib_dir "${OPENSSL_CRYPTO_LIBRARY}" DIRECTORY)
        set(_SSL_DLL_HINTS
            "${_crypto_lib_dir}"
            "${_crypto_lib_dir}/../bin")
        if(OPENSSL_ROOT_DIR)
            list(APPEND _SSL_DLL_HINTS "${OPENSSL_ROOT_DIR}/bin")
        endif()
        list(REMOVE_DUPLICATES _SSL_DLL_HINTS)

        # OpenSSL Windows DLL: libcrypto-<major>-x64.dll.
        # Glob for the major-version wildcard so this works for 3.x today and 4.x later.
        # Pick the DLL name by target architecture (x64, arm64, Win32).
        # Target architecture: compiler id first, then the VS platform name, then pointer size.
        set(_ossl_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
        if(NOT _ossl_arch)
            set(_ossl_arch "${CMAKE_VS_PLATFORM_NAME}")
        endif()
        if(_ossl_arch STREQUAL "ARM64")
            set(_ossl_dll_glob "libcrypto-*-arm64.dll")
        elseif(_ossl_arch STREQUAL "x64" OR (NOT _ossl_arch AND CMAKE_SIZEOF_VOID_P EQUAL 8))
            set(_ossl_dll_glob "libcrypto-*-x64.dll")
        else() # X86 / Win32
            set(_ossl_dll_glob "libcrypto-*.dll")
        endif()
        set(_FOUND_DLLS "")
        foreach(_hint ${_SSL_DLL_HINTS})
            if(IS_DIRECTORY "${_hint}")
                file(GLOB _matches
                    "${_hint}/${_ossl_dll_glob}")
                if(_ossl_dll_glob STREQUAL "libcrypto-*.dll")
                    list(FILTER _matches EXCLUDE REGEX "-(x64|arm64)\\.dll$") # Win32: no other-arch DLLs
                endif()
                list(APPEND _FOUND_DLLS ${_matches})
            endif()
        endforeach()
        list(REMOVE_DUPLICATES _FOUND_DLLS)

        if(_FOUND_DLLS)
            message(STATUS "OpenSSL runtime DLLs for deployment:")
            foreach(_dll ${_FOUND_DLLS})
                message(STATUS "  ${_dll}")
            endforeach()

            install(FILES ${_FOUND_DLLS}
                    DESTINATION "${RELATIVE_INSTALL_BIN_FOLDER}")

            # Derive a genex-free base for the runtime output directory.
            # CMAKE_RUNTIME_OUTPUT_DIRECTORY contains $<CONFIG> which file(COPY)
            # will not evaluate.
            if(DEFINED RUNTIME_OUTPUT_DIRECTORY AND RUNTIME_OUTPUT_DIRECTORY)
                set(_out_base "${RUNTIME_OUTPUT_DIRECTORY}")
            else()
                set(_out_base "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
                string(REGEX REPLACE "/?\\$<CONFIG(URATION)?>/?$" "" _out_base "${_out_base}")
            endif()
            if(NOT _out_base OR _out_base MATCHES "\\$<")
                set(_out_base "${CMAKE_BINARY_DIR}")
            endif()

            if(CMAKE_CONFIGURATION_TYPES)
                set(_cfgs ${CMAKE_CONFIGURATION_TYPES})
            elseif(CMAKE_BUILD_TYPE)
                set(_cfgs ${CMAKE_BUILD_TYPE})
            else()
                set(_cfgs Debug Release RelWithDebInfo MinSizeRel)
            endif()

            foreach(_cfg ${_cfgs})
                set(_dest "${_out_base}/${_cfg}")
                file(MAKE_DIRECTORY "${_dest}")
                file(COPY ${_FOUND_DLLS} DESTINATION "${_dest}")
            endforeach()

            file(MAKE_DIRECTORY "${_out_base}")
            file(COPY ${_FOUND_DLLS} DESTINATION "${_out_base}")
        else()
            message(WARNING
                "OpenSSL import library found but no runtime DLL "
                "(${_ossl_dll_glob}) was located next to them. "
                "Executables will fail to start until the DLLs are on PATH or copied "
                "next to the .exe manually.")
        endif()
    endif()
endfunction()

dep(DEPENDENCY_NAME_MACRO
    DEPENDENCIES_FOR_SHARED_LIB
    DEPENDENCIES_FOR_STATIC_LIB
    DEPENDENCIES_FOR_STATIC_PROFILE_LIB
    DEPENDENCIES_INCLUDE_PATHS)
