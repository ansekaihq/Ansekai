# Code of a game stops when its time is over: Luau asks for that in every loop and call of the code, but some functions of its library run
# long loops of their own and never ask. This makes them ask too, after every 64 KB they looked at or every 64 comparisons of a sort.
# Runs in the source directory of Luau, a second run changes nothing
function(patch file old new)
    file(READ ${file} text)
    string(FIND "${text}" "${new}" done)
    if(done EQUAL -1)
        string(FIND "${text}" "${old}" place)
        if(place EQUAL -1)
            message(FATAL_ERROR "${file} of Luau changed, look at cmake/luau-time.cmake again. It searched for:\n${old}")
        endif()
        string(REPLACE "${old}" "${new}" text "${text}")
        file(WRITE ${file} "${text}")
    endif()
endfunction()

set(strings VM/src/lstrlib.cpp)
set(tables VM/src/ltablib.cpp)

# What a loop did since it last asked, it asks again when that is a lot
patch(${strings} [==[static int str_len(lua_State* L)
{]==] [==[static void ask_time(lua_State* L, size_t& work, size_t more)
{
    work += more + 1;
    if (LUAU_LIKELY(work < 65536))
        return;

    work = 0;

    if (void (*interrupt)(lua_State*, int) = L->global->cb.interrupt)
    {
        // this interrupt is not yieldable
        L->nCcalls++;
        interrupt(L, -1);
        L->nCcalls--;
    }
}

static int str_len(lua_State* L)
{]==])

# x* over a long text, each letter is looked up in a class that can be as long
patch(${strings} [==[    while (singlematch(ms, s + i, p, ep))
        i++;
]==] [==[    size_t work = 0;
    while (singlematch(ms, s + i, p, ep))
    {
        i++;
        ask_time(ms->L, work, ep - p);
    }
]==])

# string.find of a plain text
patch(${strings} [==[static const char* lmemfind(const char* s1, size_t l1, const char* s2, size_t l2)
{]==] [==[static const char* lmemfind(lua_State* L, const char* s1, size_t l1, const char* s2, size_t l2)
{
    size_t work = 0;]==])
patch(${strings} [==[                l1 -= init - s1;
                s1 = init;
]==] [==[                l1 -= init - s1;
                s1 = init;
                ask_time(L, work, l2);
]==])
patch(${strings} [==[lmemfind(s + init - 1, ls - init + 1, p, lp)]==] [==[lmemfind(L, s + init - 1, ls - init + 1, p, lp)]==])

# string.split
patch(${strings} [==[    const char* needle = luaL_optlstring(L, 2, ",", &needleLen);
]==] [==[    const char* needle = luaL_optlstring(L, 2, ",", &needleLen);
    size_t work = 0;
]==])
patch(${strings} [==[                lua_pushlstring(L, iter, 1);
                lua_rawseti(L, -2, ++numMatches);
]==] [==[                lua_pushlstring(L, iter, 1);
                lua_rawseti(L, -2, ++numMatches);
                ask_time(L, work, 64);
]==])
patch(${strings} [==[                lua_pushlstring(L, spanStart, found - spanStart);
                lua_rawseti(L, -2, ++numMatches);
]==] [==[                lua_pushlstring(L, spanStart, found - spanStart);
                lua_rawseti(L, -2, ++numMatches);
                ask_time(L, work, 64 + (found - spanStart));
]==])
patch(${strings} [==[                    // the first and the last characters are checked inline to avoid a memcmp call at most positions
                    if (iter[0]]==] [==[                    // the first and the last characters are checked inline to avoid a memcmp call at most positions
                    ask_time(L, work, iter[0] == needle[0] && iter[needleLen - 1] == needle[needleLen - 1] ? needleLen : 0);
                    if (iter[0]]==])
patch(${strings} [==[            // exception.
            if (memcmp(iter, needle, needleLen) == 0)]==] [==[            // exception.
            ask_time(L, work, needleLen);
            if (memcmp(iter, needle, needleLen) == 0)]==])

# table.sort, two long texts take as long to compare as they are
patch(${tables} [==[inline int sort_less(lua_State* L, LuaTable* t, int i, int j, SortPredicate pred)
{]==] [==[static thread_local unsigned sort_steps = 0;

inline int sort_less(lua_State* L, LuaTable* t, int i, int j, SortPredicate pred)
{
    if (LUAU_UNLIKELY((++sort_steps & 63) == 0 || (ttisstring(&t->array[i]) && tsvalue(&t->array[i])->len > 4096)))
    {
        if (void (*interrupt)(lua_State*, int) = L->global->cb.interrupt)
        {
            // this interrupt is not yieldable
            L->nCcalls++;
            interrupt(L, -1);
            L->nCcalls--;
        }
    }
]==])
