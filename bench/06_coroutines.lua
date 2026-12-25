local co = coroutine.create(function(n)
    for i = 1, n do
        coroutine.yield(i)
    end
    return 0
end)

local sum = 0
for i = 1, 200000 do
    local ok, v = coroutine.resume(co, 200000)
    sum = sum + v
end
print(sum)
