pkgname=teka
pkgver=0.5.0
pkgrel=9
pkgdesc='Lightweight graphical launcher for installed desktop applications'
arch=('x86_64')
license=('MIT')
depends=('gdk-pixbuf2' 'glib2' 'glibc' 'gtk4' 'libpulse' 'libx11' 'libportal>=0.11')
makedepends=('pkgconf')
optdepends=('xdg-desktop-portal: portable global shortcut registration')
options=('!debug')
_teka_source_dir="$(pwd -P)"

build() {
    make -C "$_teka_source_dir" BUILD_DIR="$srcdir/build"
}

check() {
    make -C "$_teka_source_dir" BUILD_DIR="$srcdir/build" test
}

package() {
    make -C "$_teka_source_dir" BUILD_DIR="$srcdir/build" DESTDIR="$pkgdir" install
}
