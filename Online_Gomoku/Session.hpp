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

        session_ptr ssp = Get_session_ptr(ssid);
        if (ssp.get() == nullptr)
            return;
        wsserver_t::timer_ptr tp = ssp->Get_timer();

        // 1.在session永久存在的时候(tp.get() == nullptr)，设置时间为永久
        if (tp.get() == nullptr && ms == SESSION_FOREVER)
        {
            return;
        }
        // 2.在session永久存在的时候(tp.get() == nullptr)，设置删除时间为指定时间
        else if (tp.get() == nullptr && ms != SESSION_FOREVER)
        {
            wsserver_t::timer_ptr tmp_tp = _server->set_timer(ms, std::bind(&Session_manager::Remove_session, this, ssid));
            ssp->Set_timer(tmp_tp);
        }
        // 3.在session不为永久存在的时候(tp.get() != nullptr)，设置时间为永久
        else if (tp.get() != nullptr && ms == SESSION_FOREVER)
        {
            // 直接将定时时间取消，会导致定时任务被直接执行，导致session被删除
            // 所以还要重新给session管理添加原来的session
            tp->cancel();
            ssp->Set_timer(wsserver_t::timer_ptr());
            // 因为tp->cancel();不是立即执行的
            // 如果使用_session.insert(std::make_pair(ssid, ssp));添加原来的session
            // 可能会出现先添加后取消的情况，所以需要使用定时器加互斥锁来添加原来的session
            _server->set_timer(0, std::bind(&Session_manager::Append_session, this, ssp));
        }
        // 4.在session不为永久存在的时候(tp.get() != nullptr)，重置删除时间为指定时间
        // 即先把原来的删除后重新设置
        else if (tp.get() != nullptr && ms != SESSION_FOREVER)
        {
            tp->cancel();
            ssp->Set_timer(wsserver_t::timer_ptr());
            _server->set_timer(0, std::bind(&Session_manager::Append_session, this, ssp));

            wsserver_t::timer_ptr tmp_tp = _server->set_timer(ms, std::bind(&Session_manager::Remove_session, this, ssid));
            ssp->Set_timer(tmp_tp);
        }
    }

    void Remove_session(uint64_t ssid)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        _session.erase(ssid);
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