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
          _room_manager(&_table_user, &_online_manager),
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
    void http_callback(websocketpp::connection_hdl hdl)
    {
        wsserver_t::connection_ptr connect = _wsserver.get_con_from_hdl(hdl); // 获取connect连接指针
        websocketpp::http::parser::request req = connect->get_request();      // 获取客户端请求
        // std::cout << "body = " << req.get_body() << std::endl;              // 获取请求正文
        std::string method = req.get_method(); // 获取请求类型
        std::string uri = req.get_uri();       // 获取请求uri
        if(uri == "/")
            uri += "index.html";
        std::string pathname = _web_root + uri;
        std::string body;
        File_Util::Read(pathname, body);
        connect->set_body(body); // 设置应答正文
        // connect->append_header("Content-Type", "text/html");     // 设置应答数据类型
        connect->set_status(websocketpp::http::status_code::ok); // 设置应答状态码
    }

    void ws_open_callback(websocketpp::connection_hdl hdl)
    {
    }

    void ws_close_callback(websocketpp::connection_hdl hdl)
    {
    }

    void ws_msg_callback(websocketpp::connection_hdl hdl, wsserver_t::message_ptr msg)
    {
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