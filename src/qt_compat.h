#pragma once
// Qt 5.15.2 predates the removal of stdext checked iterators in MSVC 2026.
// Use the same raw pointer fallback as Qt on other compilers.
#if defined(_MSC_VER) && _MSC_VER >= 1950
#  include <QtCore/qglobal.h>
#  undef QT_MAKE_CHECKED_ARRAY_ITERATOR
#  undef QT_MAKE_UNCHECKED_ARRAY_ITERATOR
#  define QT_MAKE_CHECKED_ARRAY_ITERATOR(x,n) (x)
#  define QT_MAKE_UNCHECKED_ARRAY_ITERATOR(x) (x)
#endif
