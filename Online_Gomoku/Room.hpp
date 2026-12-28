#pragma once

#include "db.hpp"
#include "Online.hpp"
#include <algorithm>
#include <memory>
#include <cstdlib>
#include <ctime>

#define BOARD_ROW 15
#define BOARD_COL 15
#define CHESS_WHITE 1
#define CHESS_BLACK 2

typedef enum
{
    GAME_WAIT,  // 等待双方准备
    GAME_START, // 游戏进行中
    GAME_OVER   // 游戏结束
} Room_statu;

class Room : public std::enable_shared_from_this<Room>
{
public:
    Room(uint64_t room_id, Table_user *table_user, Online_manager *online_manager, wsserver_t *server)
        : _server(server), _room_id(room_id), _room_statu(GAME_WAIT), _player_count(0),
          _table_user(table_user), _online_manager(online_manager),
          _board(BOARD_ROW, std::vector<int>(BOARD_ROW, 0))
    {
        DLOG("%lu 房间创建成功！", _room_id);
    }

    void Set_ready_timer(const wsserver_t::timer_ptr &timer)
    {
        _ready_timer = timer;
    }

    void Stop_ready_timer()
    {
        if (_ready_timer)
        {
            _ready_timer->cancel();
            _ready_timer.reset();
        }
    }

    // 处理玩家准备动作
    Json::Value Ready_handler(Json::Value &req)
    {
        Json::Value resp;
        resp["optype"] = "ready_update";
        resp["room_id"] = (Json::UInt64)_room_id;

        // 1.判断房间是否处于等待状态
        if (_room_statu != GAME_WAIT)
        {
            resp["result"] = false;
            resp["reason"] = "当前房间不处于准备阶段!";
            return resp;
        }

        // 2.获取当前玩家id
        uint64_t uid = req["uid"].asUInt64();

        // 3.设置对应玩家的准备状态
        if (uid == _white_id)
            _white_ready = true;
        else if (uid == _black_id)
            _black_ready = true;
        else
        {
            resp["result"] = false;
            resp["reason"] = "该玩家不属于当前房间!";
            return resp;
        }

        // 4.返回双方准备状态
        resp["result"] = true;
        resp["white_ready"] = _white_ready;
        resp["black_ready"] = _black_ready;

        // 5.判断双方是否都已准备并在线
        if (_white_ready && _black_ready &&
            _online_manager->Is_in_game_room(_white_id) &&
            _online_manager->Is_in_game_room(_black_id))
        {
            _room_statu = GAME_START;
            _next_uid = _white_id;
            Stop_ready_timer();
            resp["optype"] = "game_start";
            resp["reason"] = "双方准备完毕，游戏开始!";
        }
        else
        {
            resp["reason"] = "等待对方准备!";
        }

        return resp;
    }

    // 同一房间跨局复用，邀请编号防止迟到的回复操作下一次邀请。
    void Rematch_handler(const Json::Value &req)
    {
        const uint64_t uid = req["uid"].asUInt64();
        const std::string op = req["optype"].asString();
        if (_room_statu != GAME_OVER || _player_count != 2 ||
            (uid != _white_id && uid != _black_id) ||
            !_online_manager->Is_in_game_room(_white_id) ||
            !_online_manager->Is_in_game_room(_black_id))
            return Send_error(uid, "rematch_error", "当前无法再战，请返回大厅。");
        if (!req["round"].isUInt64() || req["round"].asUInt64() != _round)
            return Send_error(uid, "rematch_error", "对局已更新。");

        if (op == "rematch_request" && !_inviter)
        {
            _inviter = uid;
            const uint64_t id = ++_invite_id;
            std::weak_ptr<Room> weak = shared_from_this();
            const int seconds = 15;
            _invite_timer = _server->set_timer(seconds * 1000, [weak, id](const websocketpp::lib::error_code &ec)
            {
                if (ec)
                    return;
                auto room = weak.lock();
                if (room && room->_inviter && room->_invite_id == id)
                    room->End_invite("rematch_cancel", "再战邀请已超时");
            });
            Json::Value resp = Rematch_event(op);
            resp["seconds"] = seconds;
            return Boardcast(resp);
        }

        if (!_inviter || (op != "rematch_request" &&
            (!req["invite_id"].isUInt64() || req["invite_id"].asUInt64() != _invite_id)))
            return Send_error(uid, "rematch_error", "邀请已失效。");
        if (uid == _inviter)
        {
            if (op == "rematch_cancel")
                return End_invite(op, "再战邀请已撤回");
            return Send_error(uid, "rematch_error", "正在等待对手回应。");
        }
        if (op == "rematch_reject")
            return End_invite(op, "再战邀请已拒绝");
        // 同时点击再来一局也表示双方同意。
        if (op != "rematch_accept" && op != "rematch_request")
            return Send_error(uid, "rematch_error", "无效的邀请操作。");

        Clear_invite();
        std::swap(_white_id, _black_id);
        for (auto &row : _board)
            std::fill(row.begin(), row.end(), 0);
        _next_uid = _white_id;
        ++_round;
        _room_statu = GAME_START;
        Json::Value resp = Rematch_event("rematch_start");
        resp["white_id"] = (Json::UInt64)_white_id;
        resp["black_id"] = (Json::UInt64)_black_id;
        Boardcast(resp);
    }

    // 处理下棋动作
    Json::Value Chess_handler(Json::Value &req)
    {
        Json::Value resp;

        // 0.判断双方是否准备完毕
        if (_room_statu == GAME_WAIT)
        {
            resp["optype"] = "put_chess";
            resp["result"] = false;
            resp["reason"] = "请等待双方准备完毕!";
            return resp;
        }

        // 1.判断游戏是否结束
        if (_room_statu == GAME_OVER)
        {
            resp["optype"] = "put_chess";
            resp["result"] = false;
            resp["reason"] = "游戏已经结束!";
            return resp;
        }

        // 2.判断下棋双方是否在线，若有一方掉线则另一方获胜
        uint64_t cur_uid = req["uid"].asUInt64();
        int row = req["row"].asInt();
        int col = req["col"].asInt();
        if (_online_manager->Is_in_game_room(_white_id) == false ||
            _online_manager->Is_in_game_room(_black_id) == false)
        {
            resp["optype"] = "put_chess";
            resp["result"] = true;
            resp["reason"] = "对方掉线,不战而胜!";
            resp["room_id"] = _room_id;
            resp["uid"] = cur_uid;
            resp["row"] = row;
            resp["col"] = col;
            resp["winner"] = (Json::UInt64)(_online_manager->Is_in_game_room(_white_id) == false ? _black_id : _white_id);
            return resp;
        }

        // 3.判断下棋的位置是否合理
        if (!(row >= 0 && row < BOARD_ROW && col >= 0 && col < BOARD_COL))
        {
            resp["optype"] = "put_chess";
            resp["result"] = false;
            resp["reason"] = "放置的位置超出棋盘范围!";
            return resp;
        }
        else if (_board[row][col] != 0)
        {
            resp["optype"] = "put_chess";
            resp["result"] = false;
            resp["reason"] = "放置的位置已有棋子!";
            return resp;
        }
        int cur_uid_color = cur_uid == _black_id ? CHESS_BLACK : CHESS_WHITE;
        _board[row][col] = cur_uid_color;
        _next_uid = cur_uid == _white_id ? _black_id : _white_id;

        // 4.判断下这步棋之后是否有玩家获胜
        resp["optype"] = "put_chess";
        resp["result"] = true;

        uint64_t winner_id = Check_win(row, col, cur_uid_color);
        if (winner_id != 0)
            resp["reason"] = "五星连珠,战无敌!";
        else
            resp["reason"] = "暂无获胜情况,下棋继续!";

        resp["room_id"] = _room_id;
        resp["uid"] = cur_uid;
        resp["row"] = row;
        resp["col"] = col;
        resp["winner"] = (Json::UInt64)winner_id;
        return resp;
    }

    // 处理聊天动作
    Json::Value Chat_handler(Json::Value &req)
    {
        Json::Value resp;
        // 2.判断是否含有敏感词
        std::string msg = req["message"].asString();
        auto pos = msg.find("cnm");
        if (pos != std::string::npos)
        {
            resp["optype"] = "chat";
            resp["result"] = false;
            resp["reason"] = "消息中含有敏感词!";
            return resp;
        }
        resp["optype"] = "chat";
        resp["result"] = true;
        resp["room_id"] = _room_id;
        resp["uid"] = req["uid"].asUInt64();
        resp["message"] = msg;

        return resp;
    }

    void Cancel_wait(const std::string &reason)
    {
        _room_statu = GAME_OVER;
        Stop_ready_timer();
        _player_count = 0;
        Json::Value resp;
        resp["optype"] = "game_cancel";
        resp["result"] = true;
        resp["reason"] = reason;
        resp["room_id"] = (Json::UInt64)_room_id;
        Boardcast(resp);
    }

    // 准备阶段由房间管理器统一取消，此处只处理开局后的退出。
    void Player_exit_handler(uint64_t uid)
    {
        Json::Value resp;
        // 如果是在游戏进行时退出,则对方获胜
        if (_room_statu == GAME_START)
        {
            resp["optype"] = "put_chess";
            resp["result"] = true;
            resp["reason"] = "对方掉线,不战而胜!";
            resp["room_id"] = _room_id;
            resp["uid"] = uid;
            resp["row"] = -1;
            resp["col"] = -1;
            resp["winner"] = (Json::UInt64)(uid == _black_id ? _white_id : _black_id);
            Update_players_info(resp["winner"].asUInt64(), uid);
            _room_statu = GAME_OVER;
        }
        else if (_room_statu == GAME_OVER && _player_count == 2)
        {
            resp = Rematch_event("rematch_cancel");
            resp["reason"] = "对手已离开房间";
            resp["left"] = true;
            Clear_invite();
        }
        _left_uid = uid;
        _player_count--;
        // 广播掉线信息
        if (!resp.isNull())
            Boardcast(resp);
    }

    // 总请求的处理,在函数内部，根据不同的请求类型，调用不同的处理函数，得到相应的广播响应
    void Request_handler(Json::Value &req)
    {
        Json::Value resp;

        // 判断请求的房间是否为本房间
        uint64_t room_id = req["room_id"].asUInt64();
        if (room_id != _room_id)
        {
            resp["optype"] = req["optype"].asString();
            resp["result"] = false;
            resp["reason"] = "房间号不匹配!";
            return Boardcast(resp);
        }
        // 2.根据不同的请求类型，调用不同的处理函数
        if (req["optype"].isString() && req["optype"].asString().find("rematch_") == 0)
            return Rematch_handler(req);
        if (req["optype"] == "player_ready")
        {
            resp = Ready_handler(req);
        }
        else if (req["optype"] == "put_chess")
        {
            // 首局兼容旧客户端，再战后忽略上一局延迟到达的落子。
            if ((_round > 1 || req.isMember("round")) &&
                (!req["round"].isUInt64() || req["round"].asUInt64() != _round))
                return;
            const uint64_t uid = req["uid"].asUInt64();
            if (_room_statu == GAME_START && uid != _next_uid)
                return Send_error(uid, "put_chess", "还没轮到你落子。");
            resp = Chess_handler(req);
            // 如果有人获胜，则更新数据库用户数据
            if (resp["result"].asBool() && resp["winner"].isUInt64() && resp["winner"].asUInt64() != 0)
            {
                uint64_t winner_id = resp["winner"].asUInt64();
                uint64_t loser_id = winner_id == _white_id ? _black_id : _white_id;
                Update_players_info(winner_id, loser_id);
                _room_statu = GAME_OVER;
            }
        }
        else if (req["optype"] == "chat")
        {
            resp = Chat_handler(req);
        }
        else
        {
            resp["optype"] = req["optype"].asString();
            resp["result"] = false;
            resp["reason"] = "未知请求!";
        }

        // 得到相应的广播响应
        return Boardcast(resp);
    }

    // 根据应答进行广播
    void Boardcast(Json::Value &resp)
    {
        // 对相应信息进行序列化
        std::string body;
        Json_Util::Serialize(resp, body);

        // 获取房间内所有用户的通信连接，并发送响应信息
        auto white_conn = _online_manager->Get_conn_from_game_room(_white_id);
        if (_left_uid != _white_id && white_conn.get() != nullptr)
        {
            white_conn->send(body);
        }

        auto black_conn = _online_manager->Get_conn_from_game_room(_black_id);
        if (_left_uid != _black_id && black_conn.get() != nullptr)
        {
            black_conn->send(body);
        }
    }

    uint64_t Get_room_id()
    {
        return _room_id;
    }

    Room_statu Get_room_statu()
    {
        return _room_statu;
    }

    bool Get_white_ready()
    {
        return _white_ready;
    }

    bool Get_black_ready()
    {
        return _black_ready;
    }

    int Get_player_count()
    {
        return _player_count;
    }

    void Add_white_id(uint64_t id)
    {
        _white_id = id;
        _player_count++;
    }

    void Add_black_id(uint64_t id)
    {
        _black_id = id;
        _player_count++;
    }

    uint64_t Get_white_id()
    {
        return _white_id;
    }

    uint64_t Get_black_id()
    {
        return _black_id;
    }

    ~Room()
    {
        DLOG("%lu 房间销毁成功！", _room_id);
    }

private:
    bool Is_five(int row, int col, int row_off, int col_off, int color)
    {
        int count = 1;
        int search_row = row + row_off;
        int search_col = col + col_off;
        while (search_row >= 0 && search_row < BOARD_ROW &&
               search_col >= 0 && search_col < BOARD_COL &&
               _board[search_row][search_col] == color)
        {
            count++;
            search_row += row_off;
            search_col += col_off;
        }

        search_row = row - row_off;
        search_col = col - col_off;
        while (search_row >= 0 && search_row < BOARD_ROW &&
               search_col >= 0 && search_col < BOARD_COL &&
               _board[search_row][search_col] == color)
        {
            count++;
            search_row -= row_off;
            search_col -= col_off;
        }
        return (count >= 5);
    }
    // 判断游戏是否胜利，返回胜者id，平局和无获胜情况返回0
    uint64_t Check_win(int row, int col, int color)
    {
        // 判断四个方向是否连成五个
        if (Is_five(row, col, 0, 1, color) ||
            Is_five(row, col, 1, 0, color) ||
            Is_five(row, col, 1, 1, color) ||
            Is_five(row, col, -1, 1, color))
            return color == CHESS_BLACK ? _black_id : _white_id;
        return 0;
    }

    // 更新玩家的数据库用户信息
    void Update_players_info(uint64_t winner_id, uint64_t loser_id)
    {
        _table_user->Win(winner_id);
        _table_user->Lose(loser_id);
    }

private:
    Json::Value Rematch_event(const std::string &op)
    {
        Json::Value resp;
        resp["optype"] = op;
        resp["result"] = true;
        resp["room_id"] = (Json::UInt64)_room_id;
        resp["round"] = (Json::UInt64)_round;
        resp["invite_id"] = (Json::UInt64)_invite_id;
        resp["inviter"] = (Json::UInt64)_inviter;
        return resp;
    }

    void Send_error(uint64_t uid, const std::string &op, const std::string &reason)
    {
        auto conn = _online_manager->Get_conn_from_game_room(uid);
        if (!conn)
            return;
        Json::Value resp;
        resp["optype"] = op;
        resp["room_id"] = (Json::UInt64)_room_id;
        resp["result"] = false;
        resp["reason"] = reason;
        std::string body;
        Json_Util::Serialize(resp, body);
        conn->send(body);
    }

    void Clear_invite()
    {
        _inviter = 0;
        if (_invite_timer)
        {
            _invite_timer->cancel();
            _invite_timer.reset();
        }
    }

    void End_invite(const std::string &op, const std::string &reason)
    {
        Json::Value resp = Rematch_event(op);
        resp["reason"] = reason;
        Clear_invite();
        Boardcast(resp);
    }

    wsserver_t *_server;
    uint64_t _next_uid = 0;
    uint64_t _round = 1;
    uint64_t _invite_id = 0;
    uint64_t _inviter = 0;
    uint64_t _left_uid = 0;
    wsserver_t::timer_ptr _invite_timer;
    uint64_t _room_id;
    Room_statu _room_statu;
    wsserver_t::timer_ptr _ready_timer;
    int _player_count;
    uint64_t _white_id = 0;
    uint64_t _black_id = 0;
    bool _white_ready = false; // 白棋玩家准备状态
    bool _black_ready = false; // 黑棋玩家准备状态
    Table_user *_table_user;
    Online_manager *_online_manager;
    std::vector<std::vector<int>> _board;
};

using Room_ptr = std::shared_ptr<Room>;

class Room_manager
{
public:
    Room_manager(Table_user *table_user, Online_manager *online_manager, wsserver_t *server)
        : _server(server), _next_rid(1), _table_user(table_user), _online_manager(online_manager)
    {
        DLOG("房间管理模块初始化完毕!");
    }

    // 为两个玩家创建房间
    Room_ptr Create_room(uint64_t uid1, uint64_t uid2)
    {
        // 玩家在大厅里进行匹配，匹配成功之后创建房间
        // 1.检查两位玩家是否都在大厅
        if (_online_manager->Is_in_game_hall(uid1) == false)
        {
            DLOG("玩家id: %lu 不在大厅,创建房间失败!", uid1);
            return Room_ptr();
        }
        if (_online_manager->Is_in_game_hall(uid2) == false)
        {
            DLOG("玩家id: %lu 不在大厅,创建房间失败!", uid2);
            return Room_ptr();
        }

        std::unique_lock<std::mutex> lock(_mutex);
        // 2.创建房间类
        Room_ptr rp(new Room(_next_rid, _table_user, _online_manager, _server));

        // 3.房间内加入玩家信息
        // 随机分配白黑棋
        srand(time(nullptr)); // 设置随机数种子
        if (rand() % 2)
        {
            rp->Add_black_id(uid1);
            rp->Add_white_id(uid2);
        }
        else
        {
            rp->Add_black_id(uid2);
            rp->Add_white_id(uid1);
        }

        // 4.管理房间的信息
        _rooms.insert(std::make_pair(_next_rid, rp));
        _uid_to_rid.insert(std::make_pair(uid1, _next_rid));
        _uid_to_rid.insert(std::make_pair(uid2, _next_rid));

        // 从创建房间开始计时，即使双方都没连上 /room 也能回收。
        const uint64_t rid = _next_rid++;
        rp->Set_ready_timer(_server->set_timer(READY_TIMEOUT_MS,
            [this, rid](const websocketpp::lib::error_code &ec)
            {
                if (!ec)
                    Cancel_waiting_room(rid, "准备超时，对局取消，请重新匹配!");
            }));
        return rp;
    }

    // 通过房间id查找房间类指针
    Room_ptr Get_room_by_rid(uint64_t rid)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        auto pos = _rooms.find(rid);
        if (pos == _rooms.end())
            return Room_ptr();
        return pos->second;
    }

    // 通过玩家id查找房间类指针
    Room_ptr Get_room_by_uid(uint64_t uid)
    {
        std::unique_lock<std::mutex> lock(_mutex);
        // 先找房间id
        auto it = _uid_to_rid.find(uid);
        if (it == _uid_to_rid.end())
            return Room_ptr();
        uint64_t rid = it->second;
        // 不能直接调用Get_room_by_rid，会形成锁套锁，变成死锁
        auto pos = _rooms.find(rid);
        if (pos == _rooms.end())
            return Room_ptr();
        return pos->second;
    }

    // 超时、主动退出走同一条路径。先移除索引，再在锁外通知客户端。
    void Cancel_waiting_room(uint64_t rid, const std::string &reason)
    {
        Room_ptr rp;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            auto it = _rooms.find(rid);
            if (it == _rooms.end() || it->second->Get_room_statu() != GAME_WAIT)
                return;
            rp = it->second;
            Erase_mapping_locked(rp->Get_white_id(), rid);
            Erase_mapping_locked(rp->Get_black_id(), rid);
            _rooms.erase(it);
        }
        rp->Cancel_wait(reason);
    }

    void Remove_user_in_room(uint64_t uid)
    {
        Room_ptr rp = Get_room_by_uid(uid);
        if (!rp)
            return;

        const uint64_t rid = rp->Get_room_id();
        if (rp->Get_room_statu() == GAME_WAIT)
            return Cancel_waiting_room(rid, "对方已退出，对局取消!");

        rp->Player_exit_handler(uid);
        std::lock_guard<std::mutex> lock(_mutex);
        Erase_mapping_locked(uid, rid);
        if (rp->Get_player_count() == 0)
            _rooms.erase(rid);
    }

    ~Room_manager()
    {
        DLOG("房间管理模块销毁完毕!");
    }

private:
    // 调用方持有 _mutex，避免旧房间清理时误删新房间的映射。
    void Erase_mapping_locked(uint64_t uid, uint64_t rid)
    {
        auto it = _uid_to_rid.find(uid);
        if (it != _uid_to_rid.end() && it->second == rid)
            _uid_to_rid.erase(it);
    }

    static constexpr long READY_TIMEOUT_MS = 30000;
    
private:
    wsserver_t *_server;
    uint64_t _next_rid; // 房间id计数器*
    std::mutex _mutex;
    Table_user *_table_user;
    Online_manager *_online_manager;
    std::unordered_map<uint64_t, Room_ptr> _rooms;      // 房间id和房间类指针的映射
    std::unordered_map<uint64_t, uint64_t> _uid_to_rid; // 玩家id于房间id的对应
};
