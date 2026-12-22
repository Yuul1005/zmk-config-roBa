# トラックボールの動きをキー入力に変える処理 (矢印キー・音量操作)
if(CONFIG_ROBA_BALL_ACTION)
  target_sources(app PRIVATE src/ball_action.c)
endif()
