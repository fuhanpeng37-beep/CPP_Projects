#pragma once

#include "Logger.hpp"
#include "Util.hpp"
#include "db.hpp"
#include "Online.hpp"
#include "Room.hpp"
#include <iostream>
#include <list>
#include <mutex>
#include <thread>
#include <condition_variable>

template <class T>
class Match_queue
{
public:
    Match_queue()
    {
    }

    int Get_size()
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        return _list.size();
    }

    bool Is_empty()
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        return _list.empty();
    }

    // 阻塞线程
    void Wait()
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        _cond.wait(lock);
    }

    // 入队数据，并唤醒线程
    void Push(const T &data)
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        _list.push_back(data);
        _cond.notify_all();
    }

    // 出队数据
    bool Pop(T &data)
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        if (_list.empty())
            return false;
        data = _list.front();
        _list.pop_front();
        return true;
    }

    // 移除指定数据
    void Remove(T &data)
    {
        std::unique_lock<std::mutex> lock(_mutex); // 上互斥锁
        _list.remove(data);
    }

    ~Match_queue()
    {
    }

private:
    std::list<T> _list; // 用链表而不用queue，因为后续有队列中间删除数据的需求
    std::mutex _mutex;
    std::condition_variable _cond; // 这个条件变量主要为了阻塞，队列元素<2时阻塞
};

class Match_manager
{
public:
    Match_manager(Table_user *table_user, Online_manager *online_manager, Room_manager *room_manager)
        : _table_user(table_user), _online_manager(online_manager), _room_manager(room_manager),
          _th_qingtong(std::thread(&Match_manager::th_qingtong_emtry, this)),
          _th_baiyin(std::thread(&Match_manager::th_baiyin_emtry, this)),
          _th_huangjin(std::thread(&Match_manager::th_huangjin_emtry, this))
    {
        DLOG("匹配队列管理模块初始化完成!");
    }

    // 根据天梯分数，将用户添加到合适的匹配队列
    bool Add(uint64_t uid)
    {
        // 1.根据用户ID，获取用户的信息
        Json::Value user;
        if (_table_user->Select_by_id(uid, user) == false)
        {
            DLOG("获取玩家: %lu 信息失败!", uid);
            return false;
        }
        int score = user["score"].asInt();

        // 2.根据天梯分数，添加到合适的匹配队列
        if (score < 2000)
            _q_qingtong.Push(uid);
        else if (score < 3000)
            _q_baiyin.Push(uid);
        else
            _q_huangjin.Push(uid);
        return true;
    }

    // 从匹配队列中移除指定id的用户
    bool Remove(uint64_t uid)
    {
        // 1.根据用户ID，获取用户的信息
        Json::Value user;
        if (_table_user->Select_by_id(uid, user) == false)
        {
            DLOG("获取玩家: %lu 信息失败!", uid);
            return false;
        }
        int score = user["score"].asInt();

        // 2.根据天梯分数，从合适的匹配队列中移除用户
        if (score < 2000)
            _q_qingtong.Remove(uid);
        else if (score < 3000)
            _q_baiyin.Remove(uid);
        else
            _q_huangjin.Remove(uid);
        return true;
    }

private:
    void Match_handler(Match_queue<uint64_t> &mq)
    {
        while (1)
        {
            // 1.判断队列中的人数，<2则阻塞等待
            while (mq.Get_size() < 2)
                mq.Wait();

            // 2.人数够时，将两人出队，出队失败时将另一个人添加回队列
            uint64_t uid1, uid2;
            if (!mq.Pop(uid1))
            {
                // 第二个人还没出队
                continue;
            }
            if (!mq.Pop(uid2))
            {
                this->Add(uid1);
                continue;
            }

            // 3.判断两个人是否都在大厅，如果一人掉线，将另一个人添加回队列
            auto conn1 = _online_manager->Get_conn_from_game_hall(uid1);
            if (conn1.get() == nullptr)
            {
                this->Add(uid2);
                continue;
            }
            auto conn2 = _online_manager->Get_conn_from_game_hall(uid2);
            if (conn2.get() == nullptr)
            {
                this->Add(uid1);
                continue;
            }

            // 4.给两人创建创建房间，如果创建失败，将两个人添加回队列
            Room_ptr rp = _room_manager->Create_room(uid1, uid2);
            if (rp.get() == nullptr)
            {
                this->Add(uid1);
                this->Add(uid2);
                continue;
            }

            // 5.给两个人返回匹配成功的提示应答
            Json::Value resp;
            resp["optype"] = "match_success";
            resp["result"] = true;
            std::string body;
            Json_Util::Serialize(resp, body);
            conn1->send(body);
            conn2->send(body);
        }
    }

    // 三个不同等级的线程入口函数
    void th_qingtong_emtry()
    {
        return Match_handler(_q_qingtong);
    }
    void th_baiyin_emtry()
    {
        return Match_handler(_q_baiyin);
    }
    void th_huangjin_emtry()
    {
        return Match_handler(_q_huangjin);
    }

private:
    Match_queue<uint64_t> _q_qingtong; // 三个不同等级的队列
    Match_queue<uint64_t> _q_baiyin;
    Match_queue<uint64_t> _q_huangjin;
    std::thread _th_qingtong; // 三个不同等级的队列线程
    std::thread _th_baiyin;
    std::thread _th_huangjin;
    Table_user *_table_user;
    Online_manager *_online_manager;
    Room_manager *_room_manager;
};