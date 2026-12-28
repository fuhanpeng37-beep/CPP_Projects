#pragma once

#include "Logger.hpp"
#include "Util.hpp"
#include "db.hpp"
#include "Online.hpp"
#include "Room.hpp"
#include "Session.hpp"
#include "Match.hpp"

#define WWWROOT "./wwwroot"

class Server
{
public:
    Server(const std::string &host,
           const std::string &user,
           const std::string &password,
           const std::string &database_name,
           uint16_t port = 3306)
        : _web_root(WWWROOT),
          _wsserver(),
          _table_user(host, user, password, database_name, port),
          _online_manager(),
          _room_manager(&_table_user, &_online_manager, &_wsserver),
          _session_manager(&_wsserver),
          _match_manager(&_table_user, &_online_manager, &_room_manager)
    {
        // 2.设置日志等级
        _wsserver.set_access_channels(websocketpp::log::alevel::none);

        // 3.初始化asio调度器
        _wsserver.init_asio();
        _wsserver.set_reuse_addr(true);

        // 4.设置回调函数
        _wsserver.set_http_handler(std::bind(&Server::http_callback, this, std::placeholders::_1));
        _wsserver.set_open_handler(std::bind(&Server::ws_open_callback, this, std::placeholders::_1));
        _wsserver.set_close_handler(std::bind(&Server::ws_close_callback, this, std::placeholders::_1));
        _wsserver.set_message_handler(std::bind(&Server::ws_msg_callback, this, std::placeholders::_1, std::placeholders::_2));
    }

    void Start(uint64_t port)
    {
        // 5.设置监听端口
        _wsserver.listen(port);

        // 6.开始获取新链接
        _wsserver.start_accept();

        // 7.启动服务器
        _wsserver.run();
    }

private:
    // http
    //  静态文件处理
    void file_handler(wsserver_t::connection_ptr &conn)
    {
        websocketpp::http::parser::request req = conn->get_request(); // 获取客户端请求
        std::string method = req.get_method();                        // 获取请求类型
        std::string uri = req.get_uri();                              // 获取请求uri
        if (uri.back() == '/')
            uri += "index.html";
        std::string pathname = _web_root + uri;
        std::string body;
        bool ret = File_Util::Read(pathname, body);
        if (ret) // 如果文件存在
        {
            conn->set_body(body); // 设置应答正文
            // connect->append_header("Content-Type", "text/html");     // 设置应答数据类型
            conn->set_status(websocketpp::http::status_code::ok); // 设置应答状态码
        }
        else // 文件不存在返回404界面
        {
            pathname = _web_root + "/404.html";
            File_Util::Read(pathname, body);
            conn->set_body(body);                                        // 设置应答正文
            conn->set_status(websocketpp::http::status_code::not_found); // 设置应答状态码
        }
    }

    void http_resp(wsserver_t::connection_ptr &conn, bool result, const std::string &reason,
                   websocketpp::http::status_code::value code)
    {
        Json::Value resp;
        resp["result"] = result;
        resp["reason"] = reason;
        std::string body;
        Json_Util::Serialize(resp, body);
        conn->set_body(body);
        conn->append_header("Content-Type", "application/json");
        conn->set_status(code);
    }

    // 用户登录处理
    void login_handler(wsserver_t::connection_ptr &conn)
    {
        // 1.获取请求正文
        std::string req_body = conn->get_request_body();

        // 2.对正文进行反序列化，获取用户名和密码
        Json::Value info;
        bool ret = Json_Util::Unserialize(req_body, info);
        if (!ret)
        {
            DLOG("反序列化登录信息失败");
            return http_resp(conn, false, "请求的正文格式错误!",
                             websocketpp::http::status_code::bad_request);
        }

        // 3.判断用户名和密码是否为空
        if (info["username"].isNull() || info["password"].isNull())
        {
            DLOG("用户输入用户名或密码不完整");
            return http_resp(conn, false, "请输入用户名/密码!",
                             websocketpp::http::status_code::bad_request);
        }

        // 4.在数据库进行用户登录验证操作
        if (!_table_user.Login(info))
        {
            DLOG("用户名密码错误");
            return http_resp(conn, false, "用户名密码错误!",
                             websocketpp::http::status_code::bad_request);
        }

        // 5.判断该用户是否在线
        uint64_t uid = info["id"].asUInt64();
        if (_online_manager.Is_in_game_hall(uid) ||
            _online_manager.Is_in_game_room(uid))
        {
            return http_resp(conn, false, "该账号已在线，请勿重复登录!",
                             websocketpp::http::status_code::bad_request);
        }

        // 6.登录验证成功之后，为用户创建session
        session_ptr ssp = _session_manager.Create_session(uid, LOGIN);
        if (ssp.get() == nullptr)
        {
            DLOG("创建会话失败");
            return http_resp(conn, false, "创建会话失败!",
                             websocketpp::http::status_code::internal_server_error);
        }
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_TIMEOUT);
        std::string cookie_ssid =
            "SSID=" + std::to_string(ssp->Get_ssid()) + "; Path=/; HttpOnly; SameSite=Lax";
        conn->append_header("Set-Cookie", cookie_ssid);
        return http_resp(conn, true, "登录成功!", websocketpp::http::status_code::ok);
    }

    // 用户注册处理
    void register_handler(wsserver_t::connection_ptr &conn)
    {
        // 1.获取请求正文
        std::string req_body = conn->get_request_body();

        // 2.对正文进行反序列化，获取用户名和密码
        Json::Value info;
        bool ret = Json_Util::Unserialize(req_body, info);
        if (!ret)
        {
            DLOG("反序列化注册信息失败");
            return http_resp(conn, false, "请求的正文格式错误!", websocketpp::http::status_code::bad_request);
        }

        // 3.判断用户名和密码是否为空
        if (info["username"].isNull() || info["password"].isNull())
        {
            DLOG("用户输入用户名或密码不完整");
            return http_resp(conn, false, "请输入用户名/密码!", websocketpp::http::status_code::bad_request);
        }

        // 4.在数据库进行插入操作
        if (!_table_user.Insert(info))
        {
            DLOG("数据库插入数据失败,用户名被占用");
            return http_resp(conn, false, "用户名已被占用!", websocketpp::http::status_code::bad_request);
        }

        return http_resp(conn, true, "注册用户成功!", websocketpp::http::status_code::ok);
    }

    bool Get_cookie_val(const std::string &cookie_str, const std::string &key, std::string &val)
    {
        // SSID=""; Path=/; HttpOnly; SameSite=Lax"
        // 1.先以"; "为分割符获取每一组键值对
        std::vector<std::string> cookie_arr;
        String_Util::Split(cookie_str, "; ", cookie_arr);

        // 2.再以"="为分割符获取键和值
        for (auto &str : cookie_arr)
        {
            std::vector<std::string> arr;
            String_Util::Split(str, "=", arr);
            if (arr.size() != 2)
                continue;
            if (arr[0] == key)
            {
                val = arr[1];
                return true;
            }
        }
        return false;
    }

    // 退出登录处理
    void logout_handler(wsserver_t::connection_ptr &conn)
    {
        // 1.获取请求中的cookie信息
        std::string cookie_str = conn->get_request_header("Cookie");

        // 2.从cookie中获取ssid
        std::string ssid_str;
        if (Get_cookie_val(cookie_str, "SSID", ssid_str) &&
            !ssid_str.empty() &&
            ssid_str.find_first_not_of("0123456789") == std::string::npos)
        {
            uint64_t ssid = 0;
            try
            {
                ssid = std::stoull(ssid_str);
            }
            catch (const std::exception &)
            {
                ssid = 0;
            }

            // 3.获取session指针
            session_ptr ssp = _session_manager.Get_session_ptr(ssid);
            if (ssp.get() != nullptr)
            {
                uint64_t uid = ssp->Get_uid();

                // 4.判断用户是否仍在大厅或游戏房间中
                if (_online_manager.Is_in_game_hall(uid) ||
                    _online_manager.Is_in_game_room(uid))
                {
                    return http_resp(conn, false,
                                     "请先退出游戏大厅或游戏房间!",
                                     websocketpp::http::status_code::bad_request);
                }

                // 5.删除服务器中的session
                _session_manager.Remove_session(ssid);

                DLOG("用户 %lu 退出登录成功!", uid);
            }
        }

        // 6.清除浏览器中的cookie
        conn->append_header("Set-Cookie",
                            "SSID=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");

        // 7.返回退出登录成功应答
        return http_resp(conn, true, "退出登录成功!",
                         websocketpp::http::status_code::ok);
    }

    // 获取用户信息处理
    void info_handler(wsserver_t::connection_ptr &conn)
    {
        // 1.获取请求信息中的cookie
        std::string cookie_str = conn->get_request_header("Cookie");
        if (cookie_str.empty())
        {
            DLOG("找不到cookie信息");
            return http_resp(conn, false, "找不到cookie信息,请重新登录!", websocketpp::http::status_code::bad_request);
        }

        // 2.从cookie中获取ssid
        std::string ssid_str;
        bool ret = Get_cookie_val(cookie_str, "SSID", ssid_str);
        if (!ret)
        {
            DLOG("找不到ssid信息");
            return http_resp(conn, false, "找不到ssid信息,请重新登录!", websocketpp::http::status_code::bad_request);
        }

        // 3.通过ssid获取session指针，再通过session指针获取用户id
        session_ptr ssp = _session_manager.Get_session_ptr(std::stol(ssid_str));
        if (ssp.get() == nullptr)
        {
            DLOG("找不到session_ptr信息");
            return http_resp(conn, false, "用户信息已过期,请重新登录!", websocketpp::http::status_code::bad_request);
        }
        uint64_t uid = ssp->Get_uid();

        // 4.通过用户id从数据库中获取用户信息
        Json::Value info;
        ret = _table_user.Select_by_id(uid, info);
        if (!ret)
        {
            DLOG("找不到用户信息");
            return http_resp(conn, false, "找不到用户信息,请重新登录!", websocketpp::http::status_code::bad_request);
        }

        // 5.返回用户信息，并刷新session的过期时间
        std::string body;
        Json_Util::Serialize(info, body);
        conn->set_body(body);
        conn->set_status(websocketpp::http::status_code::ok);
        conn->append_header("Content-Type", "application/json");
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_TIMEOUT);
    }

private:
    // websocket
    void ws_resp(wsserver_t::connection_ptr &conn, const std::string &optype,
                 bool result, const std::string &reason)
    {
        Json::Value resp;
        resp["optype"] = optype;
        resp["result"] = result;
        resp["reason"] = reason;
        std::string body;
        Json_Util::Serialize(resp, body);
        conn->send(body);
    }

    session_ptr Get_session_ptr_by_cookie(wsserver_t::connection_ptr &conn)
    {
        //  获取请求信息中的cookie
        std::string cookie_str = conn->get_request_header("Cookie");
        if (cookie_str.empty())
        {
            DLOG("找不到cookie信息");
            ws_resp(conn, "hall_ready", false, "找不到cookie信息,请重新登录!");
            return session_ptr();
        }

        // 从cookie中获取ssid
        std::string ssid_str;
        bool ret = Get_cookie_val(cookie_str, "SSID", ssid_str);
        if (!ret)
        {
            DLOG("找不到ssid信息");
            ws_resp(conn, "hall_ready", false, "找不到ssid信息,请重新登录!");
            return session_ptr();
        }

        // 通过ssid获取session指针，再通过session指针获取用户id
        session_ptr ssp = _session_manager.Get_session_ptr(std::stol(ssid_str));
        if (ssp.get() == nullptr)
        {
            DLOG("找不到session_ptr信息");
            ws_resp(conn, "hall_ready", false, "用户信息已过期,请重新登录!");
            return session_ptr();
        }
        return ssp;
    }

    void wsopen_game_hall(wsserver_t::connection_ptr &conn)
    {
        // 1.登录验证，判断当前用户是否成功登录
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 2.判断当前客户端是否重复登录，即是否顶号
        if (_online_manager.Is_in_game_hall(ssp->Get_uid()) ||
            _online_manager.Is_in_game_room(ssp->Get_uid()))
        {
            DLOG("该账号已登录");
            return ws_resp(conn, "hall_ready", false, "该账号已登录!");
        }

        // 匹配后直接返回大厅（例如进房前刷新），取消尚未开始的旧对局。
        Room_ptr waiting = _room_manager.Get_room_by_uid(ssp->Get_uid());
        if (waiting)
            _room_manager.Cancel_waiting_room(waiting->Get_room_id(), "对方已退出，对局取消!");

        // 3.将当前客户端连接加入游戏大厅
        _online_manager.Enter_game_hall(ssp->Get_uid(), conn);

        // 4.给客户端响应连接游戏大厅成功
        ws_resp(conn, "hall_ready", true, "进入游戏大厅成功!");

        // 5.将session的过期时间设置为永久
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_FOREVER);
    }

    void wsclose_game_hall(wsserver_t::connection_ptr &conn)
    {
        // 1.获取当前用户的session指针
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 确认当前连接属于大厅中的在线玩家
        if (_online_manager.Get_conn_from_game_hall(ssp->Get_uid()) != conn)
            return;

        // 2.将用户从游戏大厅中移除
        _online_manager.Exit_game_hall(ssp->Get_uid());

        // 3.将session的过期时间设置为默认
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_TIMEOUT);
    }

    void wsmsg_game_hall(wsserver_t::connection_ptr &conn, wsserver_t::message_ptr &msg)
    {
        // 1.获取当前用户的session指针
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 确认当前连接属于大厅中的在线玩家
        if (_online_manager.Get_conn_from_game_hall(ssp->Get_uid()) != conn)
            return;

        // 2.获取请求信息
        std::string req_body = msg->get_payload();
        Json::Value req_json;
        int ret = Json_Util::Unserialize(req_body, req_json);
        if (!ret)
        {
            DLOG("请求信息解析失败!");
            return ws_resp(conn, "unknow", false, "请求信息解析失败!");
        }

        // 3.处理请求
        // 处理开始匹配请求
        if (!req_json["optype"].isNull() && req_json["optype"].asString() == "match_start")
        {
            _match_manager.Add(ssp->Get_uid());
            return ws_resp(conn, "match_start", true, "成功进入匹配队列!");
        }
        // 处理停止匹配请求
        else if (!req_json["optype"].isNull() && req_json["optype"].asString() == "match_stop")
        {
            _match_manager.Remove(ssp->Get_uid());
            return ws_resp(conn, "match_stop", true, "匹配停止!");
        }
        // 处理其他请求
        else
        {
            return ws_resp(conn, "unknow", false, "未知通信请求!");
        }
    }

    void wsopen_game_room(wsserver_t::connection_ptr &conn)
    {
        // 1.获取当前用户的session指针
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 2.判断当前客户端是否重复登录，即是否顶号
        if (_online_manager.Is_in_game_hall(ssp->Get_uid()) ||
            _online_manager.Is_in_game_room(ssp->Get_uid()))
        {
            DLOG("该账号已登录");
            return ws_resp(conn, "room_ready", false, "该账号已登录!");
        }

        // 3.判断是否已经为当前用户创建了房间
        Room_ptr rp = _room_manager.Get_room_by_uid(ssp->Get_uid());
        if (rp.get() == nullptr)
        {
            DLOG("找不到该玩家的房间信息!");
            return ws_resp(conn, "room_ready", false, "找不到你的房间信息!");
        }

        // 新增：判断房间是否已经结束
        if (rp->Get_room_statu() == GAME_OVER)
        {
            DLOG("该房间已结束!");
            return ws_resp(conn, "room_ready", false, "该对局已结束，请重新匹配!");
        }

        // 4.将当前用户添加到游戏房间
        _online_manager.Enter_game_room(ssp->Get_uid(), conn);

        // 5.将session的过期时间设置为永久
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_FOREVER);

        // 6.准备房间的基础信息并返回客户端房间准备完毕
        Json::Value resp;
        resp["optype"] = "room_ready";
        resp["result"] = true;
        resp["reason"] = "游戏房间准备完毕";
        resp["room_id"] = (Json::UInt64)rp->Get_room_id();
        resp["uid"] = (Json::UInt64)ssp->Get_uid();
        resp["white_id"] = (Json::UInt64)rp->Get_white_id();
        resp["black_id"] = (Json::UInt64)rp->Get_black_id();
        // 新增双方准备状态
        resp["white_ready"] = rp->Get_white_ready();
        resp["black_ready"] = rp->Get_black_ready();

        std::string body;
        Json_Util::Serialize(resp, body);
        conn->send(body);
    }

    void wsclose_game_room(wsserver_t::connection_ptr &conn)
    {
        // 1.获取当前用户的session指针
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 在移除在线用户之前，也要验证连接归属，避免被拒绝的重复连接关闭时误删正常玩家。
        if (_online_manager.Get_conn_from_game_room(ssp->Get_uid()) != conn)
            return;

        // 2.将用户从在线管理中删除
        _online_manager.Exit_game_room(ssp->Get_uid());

        // 3.将session的过期时间设置为默认
        _session_manager.Set_session_expire_time(ssp->Get_ssid(), SESSION_TIMEOUT);

        // 4.将用户从房间管理中移除，房间内所有玩家退出则销毁房间
        _room_manager.Remove_user_in_room(ssp->Get_uid());
    }

    void wsmsg_game_room(wsserver_t::connection_ptr &conn, wsserver_t::message_ptr &msg)
    {
        // 1.获取当前用户的session指针
        session_ptr ssp = Get_session_ptr_by_cookie(conn);
        if (ssp.get() == nullptr)
            return;

        // 2.判断是否已经为当前用户创建了房间
        Room_ptr rp = _room_manager.Get_room_by_uid(ssp->Get_uid());
        if (rp.get() == nullptr)
        {
            DLOG("找不到该玩家的房间信息!");
            return ws_resp(conn, "unknow", false, "找不到你的房间信息!");
        }

        // 3.获取请求信息
        std::string req_body = msg->get_payload();
        Json::Value req_json;
        int ret = Json_Util::Unserialize(req_body, req_json);
        if (!ret)
        {
            DLOG("请求信息解析失败!");
            return ws_resp(conn, "unknow", false, "请求信息解析失败!");
        }

        // 4.确认当前连接属于该玩家
        uint64_t uid = ssp->Get_uid();

        if (_online_manager.Get_conn_from_game_room(uid) != conn)
            return;

        // 5.使用session中真实的用户id
        req_json["uid"] = (Json::UInt64)uid;

        // 6.通过房间模块进行消息处理
        return rp->Request_handler(req_json);
    }

private:
    void http_callback(websocketpp::connection_hdl hdl)
    {
        wsserver_t::connection_ptr conn = _wsserver.get_con_from_hdl(hdl); // 获取connect连接指针
        websocketpp::http::parser::request req = conn->get_request();      // 获取客户端请求
        std::string body = req.get_body();                                 // 获取请求正文
        std::string method = req.get_method();                             // 获取请求类型
        std::string uri = req.get_uri();                                   // 获取请求uri
        if ((method == "post" || method == "POST") && uri == "/Login")
            return login_handler(conn);
        else if ((method == "post" || method == "POST") && uri == "/Register")
            return register_handler(conn);
        else if ((method == "post" || method == "POST") && uri == "/Logout")
            return logout_handler(conn);
        else if ((method == "get" || method == "GET") && uri == "/Info")
            return info_handler(conn);
        else
            return file_handler(conn);
    }

    // websocket长连接建立之后的处理函数
    void ws_open_callback(websocketpp::connection_hdl hdl)
    {
        wsserver_t::connection_ptr conn = _wsserver.get_con_from_hdl(hdl); // 获取connect连接指针
        websocketpp::http::parser::request req = conn->get_request();      // 获取客户端请求
        std::string uri = req.get_uri();
        if (uri == "/hall") // 游戏大厅的长连接
        {
            return wsopen_game_hall(conn);
        }
        else if (uri == "/room") // 游戏房间的长连接
        {
            return wsopen_game_room(conn);
        }
    }

    // websocket长连接关闭之前的处理函数
    void ws_close_callback(websocketpp::connection_hdl hdl)
    {
        wsserver_t::connection_ptr conn = _wsserver.get_con_from_hdl(hdl); // 获取connect连接指针
        websocketpp::http::parser::request req = conn->get_request();      // 获取客户端请求
        std::string uri = req.get_uri();
        if (uri == "/hall") // 游戏大厅的长连接
        {
            return wsclose_game_hall(conn);
        }
        else if (uri == "/room") // 游戏房间的长连接
        {
            return wsclose_game_room(conn);
        }
    }

    // websocket长连接通信处理函数
    void ws_msg_callback(websocketpp::connection_hdl hdl, wsserver_t::message_ptr msg)
    {
        wsserver_t::connection_ptr conn = _wsserver.get_con_from_hdl(hdl); // 获取connect连接指针
        websocketpp::http::parser::request req = conn->get_request();      // 获取客户端请求
        std::string uri = req.get_uri();
        if (uri == "/hall") // 游戏大厅的长连接
        {
            return wsmsg_game_hall(conn, msg);
        }
        else if (uri == "/room") // 游戏房间的长连接
        {
            return wsmsg_game_room(conn, msg);
        }
    }

private:
    std::string _web_root; // 网页根目录
    wsserver_t _wsserver;
    Table_user _table_user;
    Online_manager _online_manager;
    Room_manager _room_manager;
    Session_manager _session_manager;
    Match_manager _match_manager;
};