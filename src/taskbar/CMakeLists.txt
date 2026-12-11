add_sources(TaskbarComponent.h TaskbarComponent.cpp)

if(WIN32)
  add_sources(TaskbarComponentWin.cpp TaskbarComponentWin.h WinTaskbar.h WinTaskbar.cpp)
endif(WIN32)
