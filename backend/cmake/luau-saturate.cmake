# Luau turns a double into an int with a plain cast, which C++ leaves undefined out of range: buffer.create(2^31) gave INT_MAX on ARM
# and INT_MIN on x86. The fuzzer of the plugins found it; this makes both a clamp, NaN becomes 0, the same on every machine
file(READ VM/src/lnumutils.h text)
string(REPLACE "#define luai_num2int(i, d) ((i) = (int)(d))"
               "inline int luai_saturate_int(double d) { return d != d ? 0 : d >= 2147483647.0 ? 2147483647 : d <= -2147483648.0 ? (-2147483647 - 1) : (int)d; }\n#define luai_num2int(i, d) ((i) = luai_saturate_int(d))"
               text "${text}")
string(REPLACE "#define luai_num2long(i, d) ((i) = (int64_t)(d))"
               "inline int64_t luai_saturate_long(double d) { return d != d ? 0 : d >= 9223372036854775808.0 ? INT64_MAX : d <= -9223372036854775808.0 ? INT64_MIN : (int64_t)d; }\n#define luai_num2long(i, d) ((i) = luai_saturate_long(d))"
               text "${text}")
string(FIND "${text}" "luai_saturate_long" patched)
if(patched EQUAL -1)
    message(FATAL_ERROR "the casts of lnumutils.h of Luau changed, look at cmake/luau-saturate.cmake again")
endif()
file(WRITE VM/src/lnumutils.h "${text}")
