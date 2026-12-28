#pragma once

#define SESSION_FOREVER -1
#define SESSION_TIMEOUT 30000000

#include "Logger.hpp"
#include <iostream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>

typedef websocketpp::server<websocketpp::config::asio> wsserver_t;

typedef enum
{
    LOGIN,
    UNLOGIN
} ss_statu;

class Session
{
public:
    Session(uint64_t ssid) : _ssid(ssid)
    {
        DLOG("session %p 被生成!", this);
    }

    uint64_t Get_ssid()
    {
        return _ssid;
    }

    void Set_statu(ss_statu statu)
    {
        _statu = statu;
    }

    void Set_uid(uint64_t uid)
    {
        _uid = uid;
    }

    uint64_t Get_uid()
    {
        return _uid;
    }

    bool Is_login()
    {
        return (_statu == LOGIN);
    }

    void Set_timer(const wsserver_t::timer_ptr &tp)
    {
        _tp = tp;
    }

    wsserver_t::timer_ptr Get_timer()
    {
        return _tp;
    }

    ~Session()
    {
        DLOG("session %p 被释放!", this);
    }

private:
    uint64_t _ssid;            // session标识符
    uint64_t _uid;             // session id 对应的用户id
    ss_statu _statu;           // 用户登录状态
    wsserver_t::timer_ptr _tp; // session的定时器
};

using session_ptr = std::shared_ptr<Session>;

class Session_manager
{
public:
    Session_manager(wsserver_t *server) : _server(server), _next_ssid(1)
    {
        DLOG("session管理器初始化完毕!");
    }

    session_ptr Create_session(uint64_t uid, ss_statu statu)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        session_ptr ssp(new Session(_next_ssid));
        ssp->Set_statu(statu);
        ssp->Set_uid(uid);
        _session.insert(std::make_pair(_next_ssid, ssp));
        _next_ssid++;
        return ssp;
    }

    void Append_session(session_ptr &ssp)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        _session.insert(std::make_pair(ssp->Get_ssid(), ssp));
    }

    session_ptr Get_session_ptr(uint64_t ssid)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        auto pos = _session.find(ssid);
        if (pos == _session.end())
            return session_ptr();
        return pos->second;
    }

    // 设置session的过期时间
    void Set_session_expire_time(uint64_t ssid, int ms) // ms为设置的时间
    {
        // 依赖websocketpp的定时器来实现session的生命周期管理
        // 当用户登录后，创建session，在指定时间无通信后自动删除session
        // 但当用户进入游戏大厅或游戏房间之后，这个session就应该永久存在
        // 但当用户退出游戏大厅或游戏房间之后，这个session就应该在指定时间无通信后自动删除

        // 1.获取session指针
        session_ptr ssp = Get_session_ptr(ssid);
        if (ssp.get() == nullptr)
            return;

        // 2.取消原有定时任务
        wsserver_t::timer_ptr tp = ssp->Get_timer();
        if (tp.get() != nullptr)
        {
            tp->cancel();
            ssp->Set_timer(wsserver_t::timer_ptr());
        }

        // 3.如果设置为永久存在，则无需创建定时任务
        if (ms == SESSION_FOREVER)
            return;

        // 4.创建新的定时任务
        wsserver_t::timer_ptr tmp_tp = _server->set_timer(
            ms,
            [this, ssid](const websocketpp::lib::error_code &ec)
            {
                // 定时任务被取消时，不删除session
                if (ec)
                    return;

                // 正常超时，删除session
                Remove_session(ssid);
            });

        // 5.保存新的定时器
        ssp->Set_timer(tmp_tp);
    }

    // 删除session
    void Remove_session(uint64_t ssid)
    {
        std::unique_lock<std::mutex> lock(_mutex);

        auto pos = _session.find(ssid);
        if (pos == _session.end())
            return;

        // 取消定时任务
        wsserver_t::timer_ptr tp = pos->second->Get_timer();
        if (tp.get() != nullptr)
            tp->cancel();

        // 删除session
        _session.erase(pos);

        DLOG("session %lu 删除成功!", ssid);
    }

    ~Session_manager()
    {
        DLOG("session管理器销毁完毕!");
    }

private:
    uint64_t _next_ssid;
    std::mutex _mutex;
    std::unordered_map<uint64_t, session_ptr> _session; // ssid与session类指针的映射
    wsserver_t *_server;
};