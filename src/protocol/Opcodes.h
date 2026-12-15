#pragma once

#include <cstdint>


namespace eld::protocol
{

    enum class ClientOpcode :
        std::uint8_t
    {
        Hello = 0x01,
        Walk = 0x02,
        ContentHello = 0x03,
        Chop = 0x04,
        Take = 0x05,
        Drop = 0x06,
        CancelAction = 0x07,
        Equip = 0x08,
        Unequip = 0x09,
        AttackNpc = 0x0a,
        Mine = 0x0b,
        LightLog = 0x0c
    };


    enum class ServerOpcode :
        std::uint8_t
    {
        Hello = 0x01,
        JoinRefusal = 0x02,
        WorldJoined = 0x03,
        WorldSnapshot = 0x04,
        OwnerState = 0x05,
        ActorPoses = 0x06,
        VisibleObjects = 0x07,
        VisibleGroundItems = 0x08,
        CommandReceipt = 0x09,
        ActionOutcome = 0x0a,
        TickComplete = 0x0b,
        CombatOwnerState = 0x0c,
        VisibleCombatPlayers = 0x0d,
        VisibleNpcs = 0x0e,
        CombatEvents = 0x0f,
        SkillingState = 0x10
    };

}
