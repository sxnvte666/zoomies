project('zoomies', 'c',
  version: '0.1.0',
  meson_version: '>=1.8.0',
  default_options: ['c_std=c17', 'warning_level=3', 'buildtype=release'])

xml = dependency('wayland-protocols', version: '>=1.35').get_variable('pkgdatadir')
protocols = import('wayland').scan_xml(
  'protocols/wlr-layer-shell-unstable-v1.xml',
  'protocols/wlr-screencopy-unstable-v1.xml',
  xml / 'stable/xdg-shell/xdg-shell.xml', # referenced by layer-shell
  xml / 'stable/viewporter/viewporter.xml',
  xml / 'stable/tablet/tablet-v2.xml', # referenced by cursor-shape
  xml / 'staging/cursor-shape/cursor-shape-v1.xml',
)

m = meson.get_compiler('c').find_library('m')

executable('zoomies', 'src/main.c', 'src/camera.c', protocols,
  dependencies: [
    m,
    dependency('wayland-client'),
    dependency('wayland-egl'),
    dependency('egl'),
    dependency('glesv2'),
    dependency('xkbcommon'),
  ],
  install: true)

test('camera', executable('camera_test', 'tests/camera_test.c', 'src/camera.c',
  include_directories: 'src', dependencies: m))
