# Unit tests: each module has a synthetic-media test. No external fixtures.

test_sources = files('synth.c')

tests = {
    'decode':  'test_decode.c',
    'detect':  'test_detect.c',
    'clip':    'test_clip.c',
    'loudness':'test_loudness.c',
    'beats':   'test_beats.c',
    'drift':   'test_drift.c',
    'cache':   'test_cache.c',
    'integrity':'test_integrity.c',
}

foreach name, src : tests
    exe = executable('test_' + name, [ src, test_sources ],
        include_directories: [ pp_inc, include_directories('.') ],
        dependencies: [ libprepper_dep, m_dep ])
    test(name, exe, suite: 'prepper', workdir: meson.project_source_root(), timeout: 300)
endforeach