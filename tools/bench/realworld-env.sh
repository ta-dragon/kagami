# Tools and headers without root, for fetch_realworld.py. Unpack the packages of
# docs/impl/bench/realworld.md into $1 with `dpkg -x`, then: . realworld-env.sh $1
S=$(cd "$1" && pwd)
B=$S/bin
mkdir -p "$B"
export PATH=$B:$S/usr/bin:$PATH
export LD_LIBRARY_PATH=$S/usr/lib/x86_64-linux-gnu:$S/usr/lib
export autom4te_perllibdir=$S/usr/share/autoconf AC_MACRODIR=$S/usr/share/autoconf
export AUTOM4TE=$S/usr/bin/autom4te AUTOCONF=$S/usr/bin/autoconf AUTOHEADER=$S/usr/bin/autoheader
export M4=$S/usr/bin/m4 trailer_m4=$S/usr/share/autoconf/autoconf/trailer.m4
export PERL5LIB=$S/usr/share/autoconf:$S/usr/share/automake-1.16
export AUTOMAKE_LIBDIR=$S/usr/share/automake-1.16 ACLOCAL_AUTOMAKE_DIR=$S/usr/share/aclocal-1.16
export ACLOCAL_PATH=$S/usr/share/aclocal AUTOMAKE=$S/usr/bin/automake-1.16
export ACLOCAL="$S/usr/bin/aclocal-1.16 --system-acdir=$S/usr/share/aclocal"
export PKG_CONFIG_PATH=$S/usr/lib/x86_64-linux-gnu/pkgconfig:$S/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=$S
export C_INCLUDE_PATH=$S/usr/include:$S/usr/include/x86_64-linux-gnu
export LIBRARY_PATH=$S/usr/lib/x86_64-linux-gnu
export CPPFLAGS="-I$S/usr/include -I$S/usr/include/x86_64-linux-gnu" LDFLAGS="-L$S/usr/lib/x86_64-linux-gnu"
export CMAKE_ROOT=$S/usr/share/cmake-3.22 BISON_PKGDATADIR=$S/usr/share/bison
# autom4te.cfg and libtoolize name /usr/share themselves.
sed "s|/usr/share|$S/usr/share|g" "$S/usr/share/autoconf/autom4te.cfg" > "$B/autom4te.cfg"
export AUTOM4TE_CFG=$B/autom4te.cfg
sed "s|\([\"=]\)/usr/share|\1$S/usr/share|g" "$S/usr/bin/libtoolize" > "$B/libtoolize"
chmod +x "$B/libtoolize"
export LIBTOOLIZE=$B/libtoolize
ln -sf "$S/usr/bin/automake-1.16" "$B/automake"
ln -sf "$S/usr/bin/aclocal-1.16" "$B/aclocal"
