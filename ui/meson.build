# prepper-gui: SDL3 + Vulkan + ImGui desktop interface. A separate target
# that calls libprepper's opaque handles and reads prepper.db; no DSP/STFT/
# EBU/Rekordbox logic lives here, so it folds into cyanbox cleanly.

sdl3_dep   = dependency('sdl3')
vulkan_dep = dependency('vulkan')

# Vulkan headers are not always in the default include path; fall back to a
# known local header tree when present.
fs = import('fs')
vulkan_inc = []
foreach d : ['/usr/include', '/home/pito/.local/vulkan-headers/usr/include']
    if fs.exists(d / 'vulkan' / 'vulkan.h')
        vulkan_inc = include_directories(d)
        break
    endif
endforeach

imgui_inc = include_directories('../third_party/imgui',
                                '../third_party/imgui/backends')

imgui_sources = files(
    '../third_party/imgui/imgui.cpp',
    '../third_party/imgui/imgui_draw.cpp',
    '../third_party/imgui/imgui_tables.cpp',
    '../third_party/imgui/imgui_widgets.cpp',
    '../third_party/imgui/backends/imgui_impl_sdl3.cpp',
    '../third_party/imgui/backends/imgui_impl_vulkan.cpp',
)

gui_sources = files(
    'main.cpp',
    'renderer.cpp',
    'db.cpp',
    'worker.cpp',
    'screen_library.cpp',
    'screen_forensics.cpp',
    'screen_loudness.cpp',
    'player.cpp',
)

prepper_gui = executable('prepper-gui',
    gui_sources + imgui_sources,
    include_directories: [ imgui_inc, include_directories('.'), vulkan_inc ],
    dependencies: [ libprepper_dep, sdl3_dep, vulkan_dep, sqlite3_dep,
                    threads_dep, m_dep, libavutil ],
    install: true,
)