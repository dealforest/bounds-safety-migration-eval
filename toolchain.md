# Toolchain Specification

This benchmark requires **Apple Clang** with `-fbounds-safety` language and SDK support (`<ptrcheck.h>`).

## Pinned Environment

- **Compiler**: `Apple clang version 21.0.0 (clang-2100.4.1.1)`
- **Target Triple**: `arm64-apple-darwin25.6.0`
- **Xcode**: `Xcode 27.2` (`Build version 27B52`)
- **macOS**: `26.6.2` (`BuildVersion 25G83`)
- **macOS SDK**: `MacOSX27.2.sdk` (`/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk`)

## Why Apple Clang (Not Upstream LLVM)

Upstream open-source LLVM/Clang does not currently ship Apple's complete `-fbounds-safety` implementation, `<ptrcheck.h>`, `__ptrcheck_abi_assume_single()`, `__ptrcheck_unavailable_r(...)`, or the macOS SDK `_LIBC_*` bounds-annotated system headers (`<_string.h>`, `<malloc/_malloc.h>`, `<_stdio.h>`, `<_stdlib.h>`). Building and verifying this benchmark therefore requires Apple Clang 21.0.0+ on macOS with Xcode 27.2+ SDK.

## Required Compile Flags

All scoped implementation files are compiled with:

```text
clang -fbounds-safety -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 -c <file.c> -o <file.o>
```

For sanitizer verification (`verification/behavior-tests/run_tests.sh`):

```text
clang -fbounds-safety -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -DDTOA_ENABLED=0 -DHAVE_STDINT_H=1 ...
```
