set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${COMPILER_FLAGS_THIRD_PARTY}")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${COMPILER_FLAGS_THIRD_PARTY}")

if(APPLE)
  add_subdirectory(HIDRemote)
  add_subdirectory(letsmove)
endif(APPLE)

if(USE_STATIC_MPVQT)
  # MpvQt 1.2.1 (and its master branch as of 2026-12) builds an mpv_node with
  # new[]/qstrdup in setProperty, setPropertyAsync, command and commandAsync and
  # never frees it: a small leak on every property change and command. mpv copies
  # the node during each call, async ones included, so it can be freed right
  # after. Compile a copy of mpvcontroller.cpp with those frees added instead of
  # changing the submodule. If an MpvQt update changes these lines, configuring
  # stops here: check whether upstream fixed the leak, then update or drop this.
  set(MPVQT_CONTROLLER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/mpvqt/src/mpvcontroller.cpp")
  set(MPVQT_CONTROLLER_FIXED "${CMAKE_CURRENT_BINARY_DIR}/mpvqt-fixed/mpvcontroller.cpp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MPVQT_CONTROLLER_SRC}")
  file(READ "${MPVQT_CONTROLLER_SRC}" _mpvqt_src)
  # Strings, not a list: the C++ lines contain semicolons.
  function(_mpvqt_fix old new)
    string(FIND "${_mpvqt_src}" "${old}" _pos)
    if(_pos EQUAL -1)
      message(FATAL_ERROR "MpvQt changed: the node-leak fix in external/CMakeLists.txt no longer matches:\n${old}")
    endif()
    string(REPLACE "${old}" "${new}" _out "${_mpvqt_src}")
    set(_mpvqt_src "${_out}" PARENT_SCOPE)
  endfunction()
  _mpvqt_fix(
    "    return mpv_set_property(d_ptr->m_mpv, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);\n"
    "    const int err = mpv_set_property(d_ptr->m_mpv, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);\n    d_ptr->freeNode(&node);\n    return err;\n")
  _mpvqt_fix(
    "    int err = mpv_set_property_async(d_ptr->m_mpv, id, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);\n"
    "    int err = mpv_set_property_async(d_ptr->m_mpv, id, property.toUtf8().constData(), MPV_FORMAT_NODE, &node);\n    d_ptr->freeNode(&node);\n")
  _mpvqt_fix(
    "    int err = mpv_command_node(d_ptr->m_mpv, &node, &result);\n"
    "    int err = mpv_command_node(d_ptr->m_mpv, &node, &result);\n    d_ptr->freeNode(&node);\n")
  _mpvqt_fix(
    "    return mpv_command_node_async(d_ptr->m_mpv, id, &node);\n"
    "    const int err = mpv_command_node_async(d_ptr->m_mpv, id, &node);\n    d_ptr->freeNode(&node);\n    return err;\n")
  # AUTOMOC can't find mpvcontroller.h next to the copy. The header is listed as
  # a source below instead, so its moc output is compiled with the target.
  _mpvqt_fix("#include \"moc_mpvcontroller.cpp\"\n" "")
  # Write through configure_file so an unchanged copy keeps its timestamp.
  file(WRITE "${MPVQT_CONTROLLER_FIXED}.tmp" "${_mpvqt_src}")
  configure_file("${MPVQT_CONTROLLER_FIXED}.tmp" "${MPVQT_CONTROLLER_FIXED}" COPYONLY)

  # Build MpvQt directly from sources
  add_library(MpvQt STATIC
    mpvqt/src/mpvabstractitem.cpp
    mpvqt/src/mpvcontroller.h
    "${MPVQT_CONTROLLER_FIXED}"
    mpvrenderer-wrapper.cpp
  )
  target_include_directories(MpvQt PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/mpvqt/src
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}/MpvQt
  )
  target_link_libraries(MpvQt PUBLIC
    Qt6::Quick
    ${MPV_LIBRARY}
  )
  set_target_properties(MpvQt PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    AUTOMOC ON
  )
  # Create Qt-style forwarding headers
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/MpvQt/MpvAbstractItem "#include \"mpvabstractitem.h\"\n")
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/MpvQt/MpvController "#include \"mpvcontroller.h\"\n")
endif()
