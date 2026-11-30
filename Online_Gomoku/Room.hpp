#pragma once

#include "db.hpp"
#include "Online.hpp"

#define BOARD_ROW 15
#define BOARD_COL 15
#define CHESS_WHITE 1
#define CHESS_BLACK 2

typedef enum
{
    GAME_START,
    GAME_OVER
} room_statu;

class Room
{
public:
    Room(uint64_t room_id, Table_user *table_user, Online_manager *online_manager)
        : _room_id(room_id), _room_statu(GAME_START), _player_count(0),
          _table_user(table_user), _online_manager(online_manager),
          _board(BOARD_ROW, std::vector<int>(BOARD_ROW, 0))
    {
        DLOG("%lu 房间创建成功！", _room_id);
    }

    // 处理下棋动作
    Json::Value Chess_handler(Json::Value &req)
    {
        Json::Value resp;

        // 2.判断下棋双方是否在线，若有一方掉线则另一方获胜
        uint64_t cur_uid = req["uid"].asUInt64();
        int row = req["row"].asInt();
        int col = req["col"].asInt();
        if (_online_manager->Is_in_game_room(_white_id) == false ||
            _online_manager->Is_in_game_room(_black_id) == false)
        {
            resp["optype"] = "put_chess";
            resp["result"] = "true";
            resp["reason"] = "对方掉线,不战而胜!";
            resp["room_id"] = _room_id;
            resp["uid"] = cur_uid;
            resp["row"] = row;
            resp["col"] = col;
            resp["winner"] = _online_manager->Is_in_game_room(_white_id) == false ? _black_id : _white_id;
            return resp;
        }

        // 3.判断下棋的位置是否合理
        if (_board[row][col] != 0)
        {
            resp["optype"] = "put_chess";
            resp["result"] = "false";
            resp["reason"] = "放置的位置已有棋子!";
            return resp;
        }
        int cur_uid_color = cur_uid == _black_id ? CHESS_BLACK : CHESS_WHITE;
        _board[row][col] = cur_uid_color;

        // 4.判断下这步棋之后是否有玩家获胜
        resp["optype"] = "put_chess";
        resp["result"] = "true";

        uint64_t winner_id = Check_win(row, col, cur_uid_color);
        if (winner_id != 0)
            resp["reason"] = "五星连珠,战无敌!";
        else
            resp["reason"] = "暂无获胜情况,下棋继续!";

        resp["room_id"] = _room_id;
        resp["uid"] = cur_uid;
        resp["row"] = row;
        resp["col"] = col;
        resp["winner"] = winner_id;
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
            resp["result"] = "false";
            resp["reason"] = "消息中含有敏感词!";
            return resp;
        }
        resp["optype"] = "chat";
        resp["result"] = "true";
        resp["room_id"] = _room_id;
        resp["uid"] = req["uid"].asUInt64();
        resp["message"] = msg;

        return resp;
    }

    // 处理玩家退出
    void Player_exit_handler(uint64_t uid)
    {
        Json::Value resp;
        // 如果是在游戏进行时退出,则对方获胜
        if (_room_statu == GAME_START)
        {
            resp["optype"] = "put_chess";
            resp["result"] = "true";
            resp["reason"] = "对方掉线,不战而胜!";
            resp["room_id"] = _room_id;
            resp["uid"] = uid;
            resp["row"] = -1;
            resp["col"] = -1;
            resp["winner"] = uid == _black_id ? _white_id : _black_id;
        }
        _player_count--;
        // 广播掉线信息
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
            resp["result"] = "false";
            resp["reason"] = "房间号不匹配!";
            return Boardcast(resp);
        }
        // 2.根据不同的请求类型，调用不同的处理函数
        if (req["optype"] == "put_chess")
        {
            resp = Chess_handler(req);
            // 如果有人获胜，则更新数据库用户数据
            if (resp["winner"] != 0)
            {
                uint64_t winner_id = resp["winner"].asUInt64();
                uint64_t loser_id = winner_id == _white_id ? _black_id : _white_id;
                Update_players_info(winner_id, loser_id);
                _room_statu = GAME_OVER;
            }
        }
        else if (req["optype"] == "chat")
        {
            resp = Chess_handler(req);
        }
        else
        {
            resp["optype"] = req["optype"].asString();
            resp["result"] = "false";
            resp["reason"] = "未知请求!";
        }

        // 得到相应的广播响应
        return Boardcast(resp);
    }

    // 根据应答进行广播
    void Boardcast(Json::Value &resp)
    {
        //对相应信息进行序列化
        std::string body;
        Json_Util::Serialize(resp,body);

        //获取房间内所有用户的通信连接，并发送响应信息
        auto white_conn = _online_manager->Get_conn_from_game_room(_white_id);
        if(white_conn.get() != nullptr)
        {
            white_conn->send(body);
        }
 
        auto black_conn = _online_manager->Get_conn_from_game_room(_black_id);
        if(black_conn.get() != nullptr)
        {
            black_conn->send(body);
        }
    }

    uint64_t Get_room_id()
    {
        return _room_id;
    }

    room_statu Get_room_statu()
    {
        return _room_statu;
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
    uint64_t _room_id;
    room_statu _room_statu;
    int _player_count;
    uint64_t _white_id;
    uint64_t _black_id;
    Table_user *_table_user;
    Online_manager *_online_manager;
    std::vector<std::vector<int>> _board;
};
