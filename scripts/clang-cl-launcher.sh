#!/usr/bin/env bash
# The compiler launcher the Linux build-cpp task gives CMake: runs clang-cl with /WX taken out.
# The code is held to MSVC's warnings by the Windows build; clang-cl warns about more, and those
# stay warnings here.
args=()
for a in "$@"; do
    case "$a" in
        /WX|-WX|-Werror) ;;
        # The warning level turns these on, so they go off after it.
        /W[34]|-W[34]) args+=("$a" -Wno-missing-field-initializers -Wno-missing-designated-field-initializers -Wno-unused-parameter -Wno-sign-compare) ;;
        *) args+=("$a") ;;
    esac
done
exec "${args[@]}"
