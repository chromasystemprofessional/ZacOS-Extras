# ZacCard: HyperCard stacks, read-only. The stack reader and HyperTalk
# core use no Qt, so other front ends can use them too.
qt6_print = dependency('qt6', modules: ['PrintSupport'])

zaccard_core = static_library('zaccard-core',
  'core/bytes.cpp', 'core/macfile.cpp', 'core/resources.cpp',
  'core/stack.cpp', 'core/stackwriter.cpp', 'hypertalk/hypertalk.cpp',
  cpp_args: ['-std=c++17'],
)
zaccard_inc = include_directories('core', 'hypertalk', 'render', 'ui')

zaccard_exe = executable('zacos9-zaccard',
  'main.cpp', 'alert.cpp',
  'ui/zaccardwindow.cpp', 'ui/cardview.cpp', 'ui/palettes.cpp',
  'render/cardrenderer.cpp',
  link_with: zaccard_core,
  include_directories: zaccard_inc,
  dependencies: [qt6, qt6_print],
  cpp_args: ['-std=c++17'],
  install: true,
  install_tag: 'zaccard',
)

install_data('data/zaccard.desktop',
  install_dir: get_option('datadir') / 'applications',
  install_tag: 'zaccard',
)
install_data('data/zacos9-zaccard.xml',
  install_dir: get_option('datadir') / 'mime' / 'packages',
  install_tag: 'zaccard',
)
foreach size : ['16', '32']
  install_data('data/zacos9-zaccard-' + size + '.png',
    rename: 'zacos9-zaccard.png',
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / size + 'x' + size / 'apps',
    install_tag: 'zaccard',
  )
endforeach

test('zaccard-core',
  executable('test-zaccard-core', 'tests/test_core.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    cpp_args: ['-std=c++17']),
)
test('zaccard-hypertalk',
  executable('test-zaccard-hypertalk', 'tests/test_hypertalk.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    cpp_args: ['-std=c++17']),
)
test('zaccard-writer',
  executable('test-zaccard-writer', 'tests/test_writer.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    cpp_args: ['-std=c++17']),
)
test('zaccard-render',
  executable('test-zaccard-render', 'tests/test_render.cpp',
    'render/cardrenderer.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    dependencies: qt6, cpp_args: ['-std=c++17']),
  env: ['QT_QPA_PLATFORM=offscreen'],
  timeout: 60,
)
test('zaccard-global-menu',
  executable('test-zaccard-global-menu', 'tests/test_global_menu.cpp',
    'ui/zaccardwindow.cpp', 'ui/cardview.cpp', 'ui/palettes.cpp',
    'render/cardrenderer.cpp', 'alert.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    dependencies: [qt6, qt6_print], cpp_args: ['-std=c++17']),
  env: ['QT_QPA_PLATFORM=offscreen'],
  timeout: 60,
)
test('zaccard',
  executable('test-zaccard-window',
    'tests/test_window.cpp',
    'ui/zaccardwindow.cpp', 'ui/cardview.cpp', 'ui/palettes.cpp',
    'render/cardrenderer.cpp', 'alert.cpp',
    link_with: zaccard_core, include_directories: zaccard_inc,
    dependencies: [qt6, qt6_print], cpp_args: ['-std=c++17']),
  env: ['QT_QPA_PLATFORM=offscreen'],
  timeout: 60,
)
