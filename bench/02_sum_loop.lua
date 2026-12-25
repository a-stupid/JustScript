local function main()
    local sum = 0
    for i = 1, 5000000 do
        sum = sum + i
    end
    print(sum)
end

main()
