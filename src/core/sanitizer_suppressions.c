/* =============================================================================
 * core/sanitizer_suppressions.c: tells LeakSanitizer which "leaks" to ignore
 *
 * The GPU driver (Mesa/Vulkan) allocates a little memory once, during
 * start-up, inside pthread_once(), and never frees it. That's normal for
 * a driver, but LeakSanitizer reports it at exit. Its stack shows only
 * "<unknown module>" because the driver library has already been unloaded.
 *
 * LeakSanitizer looks for a function called __lsan_default_suppressions()
 * in the program. If it exists, LeakSanitizer reads ignore rules from the
 * string it returns. Keeping the rules in code means they work everywhere,
 * including in CLion, with no environment variables to set up.
 *
 * Rule format: "leak:<function name>" ignores leaks whose allocation stack
 * passes through that function. We never call pthread_once ourselves, so
 * this can't hide a leak in OUR code. If we ever do use it, revisit this file.
 *
 * NOTE: this file must be listed in each add_executable() in CMakeLists.txt,
 * not in the perdia_core library (see the comment there for why).
 * ============================================================================= */

/* GCC defines __SANITIZE_ADDRESS__ under -fsanitize=address. Clang uses
 * __has_feature(address_sanitizer). Handle both, and compile to nothing
 * in builds without the sanitizer. */
#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define PERDIA_ASAN 1
#  endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#  define PERDIA_ASAN 1
#endif

#ifdef PERDIA_ASAN
/* The prototype keeps -Wmissing-prototypes quiet. This function is meant to
 * be found by the sanitizer runtime, not called by us. */
const char *__lsan_default_suppressions(void);

const char *__lsan_default_suppressions(void)
{
    return "leak:pthread_once\n";
}
#else
/* ISO C doesn't allow a completely empty source file; this declaration
 * keeps -Wpedantic happy. */
typedef int perdia_sanitizer_suppressions_unused;
#endif
