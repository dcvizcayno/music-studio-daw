# The General MIDI sound set (GeneralUser GS 2.0.3, see third_party/generaluser-gs).
# Downloaded once at configure time from the author's repository, pinned to a commit and
# checked against its SHA-256. Turn off with -DMS_GM_SOUNDS=OFF (the GM instruments then
# stay silent until a SoundFont is chosen or placed in Music/Music Studio/Sounds).
option(MS_GM_SOUNDS "Download and bundle the General MIDI SoundFont" ON)

set(MS_GM_SOUNDFONT "")
if(MS_GM_SOUNDS)
    set(_ms_sf2 "${CMAKE_BINARY_DIR}/sounds/GeneralUser-GS.sf2")
    set(_ms_sf2_sha256 "9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe")
    if(EXISTS "${_ms_sf2}")
        file(SHA256 "${_ms_sf2}" _ms_have)
    endif()
    if(NOT EXISTS "${_ms_sf2}" OR NOT _ms_have STREQUAL _ms_sf2_sha256)
        message(STATUS "Downloading the General MIDI SoundFont (32 MB)")
        file(DOWNLOAD
            "https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2"
            "${_ms_sf2}"
            EXPECTED_HASH SHA256=${_ms_sf2_sha256}
            TLS_VERIFY ON
            STATUS _ms_status)
        list(GET _ms_status 0 _ms_code)
        if(NOT _ms_code EQUAL 0)
            file(REMOVE "${_ms_sf2}")
            message(WARNING "Could not download the General MIDI SoundFont (${_ms_status}). "
                            "Building without it; GM instruments stay silent until one is added.")
        endif()
    endif()
    if(EXISTS "${_ms_sf2}")
        set(MS_GM_SOUNDFONT "${_ms_sf2}")
    endif()
endif()
