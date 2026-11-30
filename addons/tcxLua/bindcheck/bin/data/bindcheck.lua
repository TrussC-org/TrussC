-- Lua binding verification runner.
-- Checks that every expected binding name is actually reachable from Lua,
-- then exercises a safe subset of pure functions to confirm the call path works.

local expected = dofile(getDataPath("expected.lua"))

local report = { missing = {}, present = 0, ut_missing = {}, ut_present = 0, calls = {} }

-- 1) Existence of free functions
for _, name in ipairs(expected.functions) do
    local v = _G[name]
    if v == nil then
        table.insert(report.missing, name)
    else
        report.present = report.present + 1
    end
end

-- 2) Existence of usertypes (sol exposes them as global tables/constructors)
for _, name in ipairs(expected.usertypes) do
    local v = _G[name]
    if v == nil then
        table.insert(report.ut_missing, name)
    else
        report.ut_present = report.ut_present + 1
    end
end

-- 3) Existence of usertype MEMBERS. A reachable type NAME proves nothing about
-- its surface: the Tween double registration left "TweenFloat" resolvable while
-- every one of its methods went missing with the losing metatable, and sections
-- 1-2 stayed green throughout.
--
-- Only member FUNCTIONS, enum values and sol::var constants are probed here.
-- Indexing the type table for one of those is safe (it hands back the function
-- or the value), but doing it for a member VARIABLE makes sol2 run the property
-- getter with the type table as `self`, read it as a userdata pointer and
-- SEGFAULT -- past pcall, since it never becomes a Lua error. Nor can the
-- surface simply be enumerated: sol2 keeps members in `__sol.storage`, so
-- getmetatable(T) yields only sol2's own keys. Fields are therefore counted and
-- reported as UNCHECKED rather than silently dropped; closing that hole needs a
-- real instance of each type, which most result types cannot produce from Lua.
report.m_present, report.m_missing, report.m_expected = 0, {}, 0
local function probe(tbl)
    for typeName, members in pairs(tbl or {}) do
        local ut = _G[typeName]
        for _, m in ipairs(members) do
            report.m_expected = report.m_expected + 1
            local ok, v = pcall(function() return ut and ut[m] end)
            if ok and v ~= nil then
                report.m_present = report.m_present + 1
            else
                table.insert(report.m_missing, typeName .. "." .. m)
            end
        end
    end
end
probe(expected.methods)
probe(expected.enum_values)

report.f_unchecked = 0
for _, members in pairs(expected.fields or {}) do report.f_unchecked = report.f_unchecked + #members end

-- 4) Call a safe subset of pure functions and assert results.
local function approx(a, b) return math.abs(a - b) < 1e-4 end
local function check(label, ok)
    table.insert(report.calls, { label = label, ok = ok })
end

local function try(label, fn)
    local ok, res = pcall(fn)
    check(label, ok and res == true)
    if not ok then check(label .. " (error: " .. tostring(res) .. ")", false) end
end

-- Exercise the public health getters through their generated bindings.
if getCpuTime then
    try("process health getters", function()
        return getCpuTime() >= 0 and getCpuUsage() >= -1 and getThreadCount() >= 0
    end)
end
try("frame health getter uses seconds or unavailable sentinel", function()
    local seconds = getMaxFrameTime()
    local windowSeconds = getMaxFrameTime(3.0)
    return (seconds == -1 or seconds >= 0) and (windowSeconds == -1 or windowSeconds >= 0)
        and getMaxFrameTime(0) == -1
end)

try("clamp(5,0,3)==3",        function() return clamp(5, 0, 3) == 3 end)
try("clamp(-1,0,3)==0",       function() return clamp(-1, 0, 3) == 0 end)
try("sign(-2)==-1",           function() return sign(-2) == -1 end)
try("sq(4)==16",              function() return sq(4) == 16 end)
try("deg2rad(180)~=PI",       function() return approx(deg2rad(180), math.pi) end)
try("rad2deg(PI)~=180",       function() return approx(rad2deg(math.pi), 180) end)
try("dist(0,0,3,4)==5",       function() return approx(dist(0, 0, 3, 4), 5) end)
try("lerp(0,10,0.5)==5",      function() return approx(lerp(0, 10, 0.5), 5) end)
try("remap(5,0,10,0,100)==50",function() return approx(remap(5, 0, 10, 0, 100), 50) end)
try("min(3,7)==3",            function() return min(3, 7) == 3 end)
try("max(3,7)==7",            function() return max(3, 7) == 7 end)
try("abs(-5)==5",             function() return abs(-5) == 5 end)
try("floor(3.7)==3",          function() return floor(3.7) == 3 end)
try("ceil(3.2)==4",           function() return ceil(3.2) == 4 end)
try("round(3.5)==4",          function() return round(3.5) == 4 end)
try("wrap(7,0,5)==2",         function() return approx(wrap(7, 0, 5), 2) end)
try("fract(3.25)==0.25",      function() return approx(fract(3.25), 0.25) end)

-- Vec2 usertype construction + arithmetic
try("Vec2 ctor + add",        function()
    local a = Vec2.new(1, 2)
    local b = Vec2.new(3, 4)
    local c = a + b
    return approx(c.x, 4) and approx(c.y, 6)
end)
try("Vec2 length",            function()
    local v = Vec2.new(3, 4)
    return approx(v:length(), 5)
end)
try("Color ctor",             function()
    local col = Color.new(1, 0, 0, 1)
    return approx(col.r, 1) and approx(col.g, 0)
end)
try("Color ctor rgb (3-arg)", function()       -- default-arg arity: Color(r,g,b)
    local col = Color.new(1, 0, 0)
    return approx(col.r, 1) and approx(col.g, 0)
end)
try("Vec3 unary minus",       function()       -- operator-() 0-arg overload
    local v = -Vec3.new(1, 2, 3)
    return approx(v.x, -1) and approx(v.z, -3)
end)
try("Node present + ctor", function()
    if _G.Node == nil then return false end
    local ok = pcall(function() local n = Node.new(); return n end)
    return ok
end)
try("Serial present", function() return _G.Serial ~= nil end)
try("enum value + equality", function()       -- generated enums (usertype + sol::var)
    return BlendMode.Add == BlendMode.Add and BlendMode.Add ~= nil
end)
try("colors constant", function()             -- generated colors table (colors.json)
    return approx(colors.white.r, 1) and approx(colors.black.r, 0)
end)
try("generated constants", function()         -- kind:var constants (TAU, KEY_*, ...)
    return math.abs(TAU - 6.2831) < 0.001 and _G.KEY_SPACE ~= nil and _G.VSYNC ~= nil
end)
try("fs::path from Lua string", function()    -- tcxLuaPathAdapter: string -> path getter
    -- saveScreenshot takes const fs::path&; before the adapter a Lua string
    -- here was a SIGSEGV (null userdata deref). Result value doesn't matter,
    -- surviving the call does.
    saveScreenshot('/tmp/bindcheck_path_probe.png')
    return true
end)
try("fs::path to Lua string", function()      -- tcxLuaPathAdapter: path -> string pusher
    local p = getDataPath('bindcheck_probe.txt')
    return type(p) == 'string' and #p > 0
end)
try("ctor CALL form (generated)", function()  -- Type(...) via sol::call_constructor
    -- .new() alone passing is NOT enough: without call_constructor the
    -- usertype table has no __call and Vec3(1,2,3) dies with
    -- "attempt to call a table value". Regression check for both worlds.
    local v = Vec3(1, 2, 3)
    local c = Color(1, 0, 0)
    return approx(v.z, 3) and approx(c.r, 1)
end)
-- Ray's Hit-returning overloads + the nested result types. Existence alone would
-- not have caught the bug these replace: an UNregistered return type still lets
-- the call succeed and hands Lua a userdata with no readable members, which is
-- exactly what node:findHitNode() did with Node::HitResult before it was bound.
try("Ray:intersectSphere -> RayHit", function()
    local r = Ray(Vec3(0, 0, 10), Vec3(0, 0, -1))
    local h = r:intersectSphere(5)
    return h.hit == true and approx(h.t, 5) and approx(h.point.z, 5)
end)
try("Ray:intersectZPlane parallel miss", function()
    local r = Ray(Vec3(0, 0, 10), Vec3(0, 1, 0))
    return r:intersectZPlane().hit == false
end)
try("Ray:intersectAABB -> RayHit", function()
    local r = Ray(Vec3(0, 0, 10), Vec3(0, 0, -1))
    local h = r:intersectAABB(Vec3(-1, -1, -1), Vec3(1, 1, 1))
    return h.hit == true and approx(h.t, 9)
end)
try("Node:findHitNode -> NodeHitResult readable", function()
    local n = Node()
    local hr = n:findHitNode(Ray(Vec3(0, 0, 10), Vec3(0, 0, -1)))
    return hr:hit() == false and approx(hr.distance, 0)
end)
try("ctor CALL form (hand-written)", function()
    local f = Fbo()
    local m = Mat4()
    return f ~= nil and m ~= nil
end)

-- Each approved binding is called in both harnesses, with real Lua values.
for _, case in ipairs(dofile(bindingTestSource .. '/bindings.lua')) do
    try(case[1], case[2])
end
try("Shader.drawVertices GPU default and explicit instance count", function()
    assert(bindingTestShader:isLoaded())
    local fbo, readback = Fbo(), Image()
    fbo:allocate(8, 8)
    for _, instances in ipairs({1, 2}) do
        fbo:begin(0, 0, 0, 1)
        if instances == 1 then
            assert(select('#', bindingTestShader:drawVertices(3)) == 0)
        else
            assert(select('#', bindingTestShader:drawVertices(3, instances)) == 0)
        end
        fbo:end_fbo()
        assert(fbo:copyTo(readback))
        local color = readback:getColor(4, 4)
        assert(math.abs(color.r - instances / 2) < 0.01 and color.g == 0)
    end
    assert(fbo:save(bindingTestTemp .. '/fbo.png'):ok())
    return true
end)
try("Image operations rebuild the GPU texture", function()
    local image, fbo, readback = Image(), Fbo(), Image()
    image:allocate(4, 4)
    for y = 0, 3 do
        for x = 0, 3 do image:setColor(x, y, Color(1, 0, 0)) end
    end
    image:crop(1, 1, 2, 2)
    image:resize(4, 4)
    image:halve()
    image:mirror(true, true)
    image:mirrorH()
    image:mirrorV()
    image:update()
    fbo:allocate(8, 8)
    fbo:begin(0, 0, 0, 1)
    setColor(1, 1, 1)
    image:draw(0, 0, 8, 8)
    fbo:end_fbo()
    assert(fbo:copyTo(readback))
    local color = readback:getColor(4, 4)
    assert(color.r > 0.99 and color.g == 0 and color.b == 0,
        string.format("readback: %.3f %.3f %.3f", color.r, color.g, color.b))
    return true
end)

-- Emit machine-parseable summary via print (base lib; goes to stdout).
print("##BINDCHECK_BEGIN##")
print(string.format("functions_expected=%d", #expected.functions))
print(string.format("functions_present=%d", report.present))
print(string.format("functions_missing=%d", #report.missing))
for _, n in ipairs(report.missing) do print("MISSING_FN " .. n) end
print(string.format("usertypes_expected=%d", #expected.usertypes))
print(string.format("usertypes_present=%d", report.ut_present))
print(string.format("usertypes_missing=%d", #report.ut_missing))
for _, n in ipairs(report.ut_missing) do print("MISSING_UT " .. n) end
print(string.format("methods_expected=%d", report.m_expected))
print(string.format("methods_present=%d", report.m_present))
print(string.format("methods_missing=%d", #report.m_missing))
table.sort(report.m_missing)
for _, n in ipairs(report.m_missing) do print("MISSING_METHOD " .. n) end
print(string.format("fields_unchecked=%d", report.f_unchecked))
local call_fail = 0
for _, c in ipairs(report.calls) do
    if not c.ok then
        call_fail = call_fail + 1
        print("CALL_FAIL " .. c.label)
    end
end
print(string.format("call_checks=%d", #report.calls))
print(string.format("call_failures=%d", call_fail))
print("##BINDCHECK_END##")
