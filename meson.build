project('manzolo-disks', 'c',
  version: '3.5.0',
  license: 'MIT',
  meson_version: '>= 1.1',
  default_options: [
    'c_std=gnu11',
    'warning_level=2',
    'buildtype=release',
  ],
)

app_id = 'it.manzolo.Disks'

gtk = dependency('gtk+-3.0', version: '>= 3.22')
libm = meson.get_compiler('c').find_library('m', required: false)

add_project_arguments(
  '-DAPP_ID="@0@"'.format(app_id),
  '-DAPP_VERSION="@0@"'.format(meson.project_version()),
  # GTK callbacks rarely use all of their arguments.
  '-Wno-unused-parameter',
  '-Wno-missing-field-initializers',
  language: 'c',
)

# The languages besides English, as tables of the program itself.
python = import('python').find_installation()
translations = custom_target('translations',
  input: ['po/it.po'],
  output: 'translations.c',
  command: [python, files('po/po.py'), 'c', '@OUTPUT@', '@INPUT@'],
  depend_files: files('po/po.py'),
)

# Everything but main() is a library, so that the tests can link it.
core = static_library('disks-core',
  translations,
  'src/diskview.c',
  'src/engine.c',
  'src/i18n.c',
  'src/model.c',
  'src/settings.c',
  'src/window.c',
  dependencies: [gtk, libm],
  include_directories: include_directories('src'),
)
core_dep = declare_dependency(
  link_with: core,
  include_directories: include_directories('src'),
  dependencies: [gtk, libm],
)

disks_exe = executable('manzolo-disks', 'src/main.c',
  dependencies: core_dep,
  install: true,
)

install_data('data' / app_id + '.desktop',
  install_dir: get_option('datadir') / 'applications',
)
install_data('data' / app_id + '.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps',
)
# So that pkexec asks for the password with words of ours, and keeps the yes
# for a few minutes: the tool is run more than once for one copy.
configure_file(
  input: 'data' / app_id + '.policy.in',
  output: app_id + '.policy',
  configuration: {'TOOL': get_option('tool')},
  install_dir: get_option('datadir') / 'polkit-1' / 'actions',
)

# None of these needs a display, nor a disk.
foreach name : ['model', 'engine', 'settings']
  test(name,
    executable('test-' + name, 'tests' / 'test-' + name + '.c',
      dependencies: core_dep,
    ),
    env: ['FAKE_TOOL=' + meson.current_source_dir() / 'tests' / 'fake-tool.sh'],
  )
endforeach

test('translations', python,
  args: [files('po/po.py'), 'check', meson.current_source_dir()],
)

# The real window on a display that nobody sees, driven as a person would,
# with a tool that only talks: see tests/gui-snapshot.sh.
gui_snapshot = executable('gui-snapshot', 'tests' / 'gui-snapshot.c',
  dependencies: core_dep,
  build_by_default: false,
)
test('gui', find_program('tests' / 'gui-snapshot.sh'),
  args: [meson.current_build_dir() / 'snapshots'],
  env: ['GUI_SNAPSHOT_BUILD=' + meson.current_build_dir()],
  depends: [gui_snapshot, disks_exe],
  timeout: 300,
  is_parallel: false,
  suite: 'window',
)

# The same window told what to do from the command line, for a run with the
# real tool in a machine made for it (see the README).
executable('gui-drive', 'tests' / 'gui-drive.c',
  dependencies: core_dep,
  build_by_default: false,
)
