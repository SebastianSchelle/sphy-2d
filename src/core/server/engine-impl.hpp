#ifndef ENGINE_IMPL_HPP
#define ENGINE_IMPL_HPP

#include "comp-tag.hpp"
#include "engine.hpp"
#include "free-vector.hpp"
#include "net-shared.hpp"
#include "protocol.hpp"
#include "sector.hpp"

namespace sphys
{

template <typename Component> void Engine::registerSlowDumpComponent()
{
    const std::string name = Component::NAME;
    for (auto& component : slowDumpComponents)
    {
        if (component.componentName == name)
        {
            return;
        }
    }

    slowDumpComponents.push_back(CompClientDump(
        name,
        [this, name](const net::ConnectData* connectData,
                     ecs::PtrHandle* ptrHandle)
        {
            prot::MsgComposer mcomp(net::SendType::UDP,
                                    connectData->udpEndpoint);
            mcomp.startCommand(prot::cmd::SLOW_DUMP, 0);
            mcomp.ser->value4b(hashConst(name.c_str()));

            uint16_t entityCntMessage = 0;
            const int sectorCount = ptrHandle->world->getSectorCount();
            for (int sectorIdx = 0; sectorIdx < sectorCount; ++sectorIdx)
            {
                world::Sector* sector = ptrHandle->world->getSector(sectorIdx);
                auto* reg = sector->getRegistry()->getRegistry();
                size_t rewindPos = mcomp.ser->adapter().currentWritePos();
                mcomp.ser->value4b(sector->getId());
                size_t cntPos = mcomp.ser->adapter().currentWritePos();
                mcomp.ser->value2b((uint16_t)0);

                // Go through entities in sector and append component if it
                // exists
                uint16_t entityCntSector = 0;
                reg->view<ecs::EntityId, Component, ecs::tag::Selectable>()
                    .each(
                        [ptrHandle,
                         this,
                         &mcomp,
                         &entityCntSector,
                         &entityCntMessage,
                         &cntPos,
                         &rewindPos,
                         &name,
                         sector](auto entity, auto& entityId, auto& component)
                        {
                            mcomp.ser->object(entityId);
                            mcomp.ser->object(component);
                            entityCntSector++;
                            entityCntMessage++;

                            // Flush if packet limit is reached
                            if (mcomp.ser->adapter().currentWritePos() + 6
                                > prot::kMaxSerializedChunkBytes)
                            {
                                // Always update entity count in sector,
                                // min. one entity
                                size_t sectorEndPos =
                                    mcomp.ser->adapter().currentWritePos();
                                mcomp.ser->adapter().currentWritePos(cntPos);
                                mcomp.ser->value2b(entityCntSector);
                                mcomp.ser->adapter().currentWritePos(
                                    sectorEndPos);
                                mcomp.execute(sendQueue);
                                mcomp.resetData();
                                // Write message and sector header
                                mcomp.startCommand(prot::cmd::SLOW_DUMP, 0);
                                mcomp.ser->value4b(hashConst(name.c_str()));
                                rewindPos =
                                    mcomp.ser->adapter().currentWritePos();
                                mcomp.ser->value4b(sector->getId());
                                cntPos = mcomp.ser->adapter().currentWritePos();
                                mcomp.ser->value2b((uint16_t)0);
                                entityCntSector = 0;
                                entityCntMessage = 0;
                            }
                        });
                // Update entity count or rewind if no entities in sector
                if (entityCntSector > 0)
                {
                    size_t sectorEndPos =
                        mcomp.ser->adapter().currentWritePos();
                    mcomp.ser->adapter().currentWritePos(cntPos);
                    mcomp.ser->value2b(entityCntSector);
                    mcomp.ser->adapter().currentWritePos(sectorEndPos);
                }
                else
                {
                    mcomp.ser->adapter().currentWritePos(rewindPos);
                }
            }

            if (entityCntMessage != 0)
            {
                mcomp.execute(sendQueue);
            }
        }));
}

template <typename Component>
void Engine::registerActiveSectorDumpComponent(DumpFilter filter)
{
    const std::string name = Component::NAME;
    for (auto& component : activeSectorUpdates)
    {
        if (component.componentName == name)
        {
            return;
        }
    }

    activeSectorUpdates.push_back(CompActiveSectorUpdate(
        name,
        [this, name, filter](const net::ConnectData* connectData,
                             uint32_t sectorId,
                             ecs::PtrHandle* ptrHandle)
        {
            prot::MsgComposer mcomp(net::SendType::UDP,
                                    connectData->udpEndpoint);
            mcomp.startCommand(prot::cmd::ACTIVE_SECTOR_UPDATE, 0);
            mcomp.ser->value4b(hashConst(name.c_str()));

            uint16_t entityCntMessage = 0;
            world::Sector* sector = ptrHandle->world->getSector(sectorId);
            auto* reg = sector->getRegistry()->getRegistry();

            size_t rewindPos = mcomp.ser->adapter().currentWritePos();
            mcomp.ser->value4b(sector->getId());
            size_t cntPos = mcomp.ser->adapter().currentWritePos();
            mcomp.ser->value2b((uint16_t)0);

            // Go through entities in sector and append component if it
            // exists
            reg->view<ecs::EntityId, Component>().each(
                [ptrHandle,
                 this,
                 &mcomp,
                 &entityCntMessage,
                 &cntPos,
                 &rewindPos,
                 &name,
                 &filter,
                 &reg,
                 sector](auto entity, auto& entityId, auto& component)
                {
                    switch (filter)
                    {
                        case DumpFilter::All:
                            break;
                        case DumpFilter::Selectable:
                        {
                            if (!reg->all_of<ecs::tag::Selectable>(entity))
                            {
                                return;
                            }
                        }
                        break;
                        default:
                            break;
                    }
                    mcomp.ser->object(entityId);
                    mcomp.ser->object(component);
                    entityCntMessage++;

                    // Flush if packet limit is reached
                    if (mcomp.ser->adapter().currentWritePos() + 6
                        > prot::kMaxSerializedChunkBytes)
                    {
                        // Always update entity count in sector, min.
                        // one entity
                        size_t sectorEndPos =
                            mcomp.ser->adapter().currentWritePos();
                        mcomp.ser->adapter().currentWritePos(cntPos);
                        mcomp.ser->value2b(entityCntMessage);
                        mcomp.ser->adapter().currentWritePos(sectorEndPos);
                        mcomp.execute(sendQueue);
                        mcomp.resetData();
                        // Write message and sector header
                        mcomp.startCommand(prot::cmd::ACTIVE_SECTOR_UPDATE, 0);
                        mcomp.ser->value4b(hashConst(name.c_str()));
                        rewindPos = mcomp.ser->adapter().currentWritePos();
                        mcomp.ser->value4b(sector->getId());
                        cntPos = mcomp.ser->adapter().currentWritePos();
                        mcomp.ser->value2b((uint16_t)0);
                        entityCntMessage = 0;
                    }
                });
            if (entityCntMessage != 0)
            {
                size_t sectorEndPos = mcomp.ser->adapter().currentWritePos();
                mcomp.ser->adapter().currentWritePos(cntPos);
                mcomp.ser->value2b(entityCntMessage);
                mcomp.ser->adapter().currentWritePos(sectorEndPos);
                mcomp.execute(sendQueue);
            }
        }));
}

template <class T>
void Engine::sendOpoolData(
    def::ClientInfo* client,
    world::Sector* sector,
    long frametime,
    uint16_t cmdId,
    size_t junkSize,
    std::function<void(bitsery::Serializer<OutputAdapter>& ser,
                       T&,
                       typename con::FreeVec<T>::Handle handle)> serClb)
{
    prot::MsgComposer mcomp(net::SendType::UDP, client->connectData.udpEndpoint);
    if (sector)
    {
        mcomp.startCommand(cmdId, CMD_FLAG_SNAPSHOT);
        mcomp.ser->value4b(sector->getId());
        mcomp.ser->value8b(frametime);
        sector->foreachOpool<T>(
            [client, sector, &mcomp, this, cmdId, serClb, junkSize, frametime](
                T& item, con::FreeVec<T>::Handle handle)
            {
                serClb(*mcomp.ser, item, handle);
                if (mcomp.ser->adapter().currentWritePos() + junkSize
                    > prot::kMaxSerializedChunkBytes)
                {
                    mcomp.execute(sendQueue);
                    mcomp.resetData();
                    mcomp.startCommand(cmdId, CMD_FLAG_SNAPSHOT);
                    mcomp.ser->value4b(sector->getId());
                    mcomp.ser->value8b(frametime);
                }
                return con::FreeVecForeachRet::OK;
            });
        // Also without objects, so the client knows that there are none
        mcomp.execute(sendQueue);
    }
}

template <class T>
void Engine::sendOpoolChanges(
    def::ClientInfo* client,
    world::Sector* sector,
    opool::ObjectPool<T>& pool,
    long frametime,
    uint16_t cmdId,
    size_t junkSize,
    std::function<void(bitsery::Serializer<OutputAdapter>& ser,
                       T&,
                       typename con::FreeVec<T>::Handle handle)> serClb)
{
    auto send = [&](uint8_t flags, auto&& visit)
    {
        prot::MsgComposer mc(net::SendType::UDP,
                             client->connectData.udpEndpoint);
        auto start = [&]()
        {
            mc.startCommand(cmdId, flags);
            mc.ser->value4b(sector->getId());
            mc.ser->value8b(frametime);
        };
        start();
        visit(
            [&](T& item, typename con::FreeVec<T>::Handle handle)
            {
                serClb(*mc.ser, item, handle);
                if (mc.ser->adapter().currentWritePos() + junkSize
                    > prot::kMaxSerializedChunkBytes)
                {
                    mc.execute(sendQueue);
                    mc.resetData();
                    start();
                }
            });
        if (mc.ser->adapter().currentWritePos()
            > prot::MsgComposer::HeaderSize + 12)
        {
            mc.execute(sendQueue);
        }
    };
    send(0, [&pool](auto&& clb) { pool.foreachNew(clb); });
    send(CMD_FLAG_DESTROYED,
         [&pool](auto&& clb) { pool.foreachDestroyed(clb); });
}

}  // namespace sphys

#endif