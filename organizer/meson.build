# zacOrganizer: the four Claris Organizer-style modules and the folder watcher
# for the Phone extra's .ics exports.  The core is separate from the window so
# the readers, recurrence rules and phone import can be tested without a
# display.

organizer_core = static_library('organizer-core',
  'src/model.cpp',
  'src/ical.cpp',
  'src/vcard.cpp',
  'src/store.cpp',
  'src/phone.cpp',
  'src/googlecalendar.cpp',
  'src/googlecontacts.cpp',
  dependencies: qt6,
  cpp_args: ['-std=c++17'],
)
organizer_inc = include_directories('src')
organizer_dep = declare_dependency(
  link_with: organizer_core,
  include_directories: organizer_inc,
  dependencies: qt6,
)

organizer_ui_sources = files(
  'src/mainwindow.cpp',
  'src/calendarpage.cpp',
  'src/calendarview.cpp',
  'src/contactspage.cpp',
  'src/notes_page.cpp',
  'src/taskspage.cpp',
  'src/dialogs.cpp',
  'src/googleaccountdialog.cpp',
  'src/platinum.cpp',
  'src/usbphone.cpp',
)

organizer_exe = executable('zacos9-organizer',
  'src/main.cpp',
  organizer_ui_sources,
  link_with: organizer_core,
  include_directories: organizer_inc,
  dependencies: qt6,
  cpp_args: ['-std=c++17'],
  install: true,
  install_tag: 'organizer',
)

install_data('data/zacorganizer.desktop',
  install_dir: get_option('datadir') / 'applications',
  install_tag: 'organizer',
)
organizer_fs = import('fs')
if organizer_fs.exists('data/google-client.json')
  install_data('data/google-client.json',
    install_dir: get_option('datadir') / 'zacos9',
    install_tag: 'organizer',
  )
endif
foreach size : ['16', '32', '64']
  install_data('data/zacos9-organizer-' + size + '.png',
    rename: 'zacos9-organizer.png',
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / size + 'x' + size / 'apps',
    install_tag: 'organizer',
  )
endforeach

test('organizer-ical',
  executable('test-organizer-ical', 'tests/test_ical.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer-vcard',
  executable('test-organizer-vcard', 'tests/test_vcard.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer-store',
  executable('test-organizer-store', 'tests/test_store.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer-phone',
  executable('test-organizer-phone', 'tests/test_phone.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer-google',
  executable('test-organizer-google', 'tests/test_google.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer-google-contacts',
  executable('test-organizer-google-contacts', 'tests/test_googlecontacts.cpp',
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
)
test('organizer',
  executable('test-organizer-window', 'tests/test_window.cpp', organizer_ui_sources,
    dependencies: qt6, include_directories: organizer_inc, link_with: organizer_core,
    cpp_args: ['-std=c++17']),
  env: ['QT_QPA_PLATFORM=offscreen'],
  timeout: 60,
)
