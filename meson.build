# Copyright © 2026, Lynne. BSD-2-Clause, see LICENSE.md.

project('prepper',
    [ 'c', 'cpp' ],
    license: 'BSD-2-Clause',
    default_options: [
        'buildtype=debugoptimized',
        'c_std=c23',
        'cpp_std=c++17',
        'warning_level=1',
        'b_ndebug=if-release',
    ],
    version: '0.1.0',
    meson_version: '>=1.4.0',
)

cc = meson.get_compiler('c')
add_project_arguments('-D_GNU_SOURCE', language: 'c')
m_dep = cc.find_library('m', required: false)
threads_dep = dependency('threads')

# Decoder stack: ffmpeg (same as cyanbox src/audio/decode.c).
libavformat  = dependency('libavformat')
libavcodec   = dependency('libavcodec')
libavutil    = dependency('libavutil')
libswresample = dependency('libswresample')

# Cache: SQLite >= 3.44 (cyanbox's stick DB floor) and libcrypto for SHA-256.
sqlite3_dep = dependency('sqlite3', version: '>= 3.44')
crypto_dep  = dependency('libcrypto')

# Loudness: libebur128 (EBU R128 / BS.1770), as cyanbox's wildchild uses.
ebur128_dep = dependency('libebur128')

# Beats backend: stub always; cyanbox links cyanbox's cb_analysis + beatthis.
beats_backend = get_option('beats-backend')
cyanbox_dep = []
pp_have_cyanbox = false
if beats_backend == 'cyanbox'
    cyanbox_path = get_option('cyanbox-path')
    cyanbox_proj = subproject('cyanbox', default_options: [
        'wrap_mode=nofallback',
    ], subdir: cyanbox_path)
    # cyanbox exposes its analysis library through this dependency.
    cyanbox_dep = cyanbox_proj.get_variable('cb_analysis_dep')
    pp_have_cyanbox = true
endif

pp_inc = include_directories('include')

subdir('src')
subdir('cli')
subdir('tests')

# Desktop GUI: a separate target calling libprepper + prepper.db. Gated so
# headless/CLI builds never touch it.
if get_option('gui')
    subdir('ui')
endif

pkg = import('pkgconfig')
pkg.generate(libprepper,
    name: 'prepper',
    description: 'Audio forensics, loudness and beat-drift auditing',
    subdirs: 'prepper')