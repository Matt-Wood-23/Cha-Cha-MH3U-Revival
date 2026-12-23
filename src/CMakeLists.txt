# Hand-written game code replacing recompiled functions (config/overrides.txt lists them; CLAUDE.md conventions).
add_library(mh3u_game_src STATIC game/boot_prompts.cpp game/boot_prompts.h game/filters.cpp game/filters.h
  game/frame_limit.cpp game/frame_limit.h game/monster_hp.cpp game/monster_hp.h game/text_trace.cpp game/text_trace.h game/item_sets.cpp game/item_sets.h
  game/carving.cpp game/carving.h game/delivery.cpp game/delivery.h game/quest_markers.cpp game/quest_markers.h game/menu_mouse.cpp game/menu_mouse.h
  game/camera_speed.cpp game/camera_speed.h game/modern_camera.cpp game/modern_camera.h game/play_log.cpp game/play_log.h game/windpress.cpp game/windpress.h game/grab_escape.cpp game/grab_escape.h game/hammer_spin.cpp game/hammer_spin.h game/lance_charge.cpp game/lance_charge.h game/wyverns_fire.cpp game/wyverns_fire.h game/sns_dive.cpp game/sns_dive.h game/bowgun_aim.cpp game/bowgun_aim.h game/shell_tickrate.cpp game/shell_tickrate.h game/widescreen.cpp game/widescreen.h game/desert_boats.cpp game/desert_boats.h
  game/game_options.cpp game/game_options.h game/gui_util.cpp game/gui_util.h
  game/settings_page.cpp game/settings_page.h
  game/mods.cpp game/mods.h game/transmog.cpp game/transmog.h game/dlc_menu.cpp game/dlc_menu.h game/field_gfx.cpp game/field_gfx.h
  game/patch_runtime.cpp game/patch_runtime.h game/loclac.cpp game/loclac.h game/gear3g.cpp game/gear3g.h
  game/soft_keyboard.cpp game/soft_keyboard.h game/event_quest_fix.cpp game/event_quest_fix.h
  game/buff_icons.cpp game/buff_icons.h game/hud_timers.cpp game/hud_timers.h game/preview_turn.cpp game/preview_turn.h game/alatreon_turn.cpp game/alatreon_turn.h
  game/monster_turns.cpp game/monster_turns.h game/monster_notice.cpp game/monster_notice.h
  game/lang.cpp game/lang.h game/game_addr.h)
target_include_directories(mh3u_game_src PUBLIC game)
target_link_libraries(mh3u_game_src PUBLIC mh3u_recomp_game mh3u_core)
if(MH3U_JP)
  # the US function names this code calls, as the JP executable's (generated: game/jp_symbols.h)
  if(MSVC)
    target_compile_options(mh3u_game_src PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/game/jp_symbols.h")
  else()
    target_compile_options(mh3u_game_src PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/game/jp_symbols.h")
  endif()
endif()
if(NOT ANDROID)
  add_executable(patch_check tests/patch_check.cpp)
  target_link_libraries(patch_check PRIVATE mh3u_game_src mh3u_recomp_core)
  add_test(NAME patch_check COMMAND patch_check "${MH3U_REPO_ROOT}")
  set_tests_properties(patch_check PROPERTIES SKIP_RETURN_CODE 77)
endif()
