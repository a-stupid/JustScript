local Vec = {}
Vec.__index = Vec
function Vec.__add(a, b)
    return setmetatable({ x = a.x + b.x, y = a.y + b.y }, Vec)
end
function Vec.new(x, y)
    return setmetatable({ x = x, y = y }, Vec)
end
function Vec:dot(other)
    return self.x * other.x + self.y * other.y
end

local v = Vec.new(1, 2)
local step = Vec.new(1, 1)
local acc = 0
for i = 1, 200000 do
    v = v + step
    acc = acc + v:dot(step)
end
print(acc)
