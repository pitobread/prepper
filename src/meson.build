# libprepper: the audit library. Clean boundary for a future cyanbox merge —
# no UI, no Rekordbox/ANLZ export, no global state.

pp_sources = files(
    'internal.c',
    'decode.c',
    'detect.c',
    'clip.c',
    'loudness.c',
    'beats.c',
    'beats_stub.c',
    'cache.c',
    'audit.c',
)

pp_deps = [ m_dep, threads_dep, libavformat, libavcodec, libavutil,
            libswresample, sqlite3_dep, crypto_dep, ebur128_dep ]

if pp_have_cyanbox
    pp_sources += files('beats_cyanbox.c')
    pp_deps += cyanbox_dep
    add_project_arguments('-DPP_HAVE_CYANBOX', language: 'c')
endif

libprepper = static_library('prepper',
    pp_sources,
    include_directories: pp_inc,
    dependencies: pp_deps,
    install: true,
)

libprepper_dep = declare_dependency(
    link_with: libprepper,
    include_directories: pp_inc,
    dependencies: pp_deps,
)