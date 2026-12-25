local function make_adder(x)
    local acc = x
    return function(d)
        acc = acc + d
        return acc
    end
end

local sum = 0
for i = 1, 200000 do
    local add = make_adder(i)
    sum = sum + add(1) + add(2)
end
print(sum)
