# Numeric state survives reloads. Change the increment while running.
on take
    add loot $value
    add alert 0.25
    clamp alert 0 1
    if alert >= 0.5
        emit investigate $alert
    end
end
on break
    set alert 1
    emit investigate $alert
end
on tick
    add alert $value
    clamp alert 0 1
    set exposure $alert
    mul exposure -0.35
end
