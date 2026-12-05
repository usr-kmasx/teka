pkgname=teka
pkgver=0.3.0
pkgrel=1
pkgdesc='Lightweight graphical launcher for installed desktop applications'
arch=('x86_64')
depends=('glib2' 'glibc' 'gtk4' 'libx11')
makedepends=('pkgconf')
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
