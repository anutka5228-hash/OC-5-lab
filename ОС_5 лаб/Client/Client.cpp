#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <iostream>
#include <cstring>
#include <string>
#include "../common.h"

using namespace std;

// ---------- удобный ввод: всё читаем строками ----------

int readInt(const char* text)
{
    while (true)
    {
        cout << text;
        string s;
        getline(cin, s);
        try { return stoi(s); }
        catch (...) { cout << "Enter a number!" << endl; }
    }
}

double readDouble(const char* text)
{
    while (true)
    {
        cout << text;
        string s;
        getline(cin, s);
        try { return stod(s); }
        catch (...) { cout << "Enter a number!" << endl; }
    }
}

void waitEnter(const char* text)
{
    cout << text;
    string s;
    getline(cin, s);
}

// ---------- обмен с сервером ----------

// отправить запрос и получить ответ
bool talk(HANDLE pipe, const Request& req, Response& resp)
{
    DWORD n;
    if (!WriteFile(pipe, &req, sizeof(req), &n, NULL)) return false;
    if (!ReadFile(pipe, &resp, sizeof(resp), &n, NULL)) return false;
    return n == sizeof(resp);
}

void printEmployee(const employee& e)
{
    cout << "ID: " << e.num << ", name: " << e.name << ", hours: " << e.hours << endl;
}

void modifyRecord(HANDLE pipe)
{
    Request req;
    Response resp;
    memset(&req, 0, sizeof(req));

    req.op = OP_WRITE;
    req.id = readInt("Enter employee ID: ");
    cout << "Sending request (if somebody else uses this record, wait)..." << endl;
    if (!talk(pipe, req, resp)) { cout << "Connection error" << endl; return; }
    if (resp.status == ST_NOT_FOUND) { cout << "No such employee" << endl; return; }
    if (resp.status != ST_OK) { cout << "Server error" << endl; return; }

    cout << "Current record:" << endl;
    printEmployee(resp.emp);

    // новые значения полей (ID менять нельзя - он ключ)
    employee e = resp.emp;
    cout << "Enter new name: ";
    string name;
    getline(cin, name);
    memset(e.name, 0, sizeof(e.name));
    strncpy(e.name, name.c_str(), 9);
    e.hours = readDouble("Enter new hours: ");

    waitEnter("Press Enter to SEND the modified record to server...");
    req.op = OP_SAVE;
    req.emp = e;
    if (!talk(pipe, req, resp) || resp.status != ST_OK)
        cout << "Save failed" << endl;
    else
        cout << "Record saved" << endl;

    waitEnter("Press Enter to FINISH access to the record...");
    req.op = OP_END;
    talk(pipe, req, resp);
}

void readRecord(HANDLE pipe)
{
    Request req;
    Response resp;
    memset(&req, 0, sizeof(req));

    req.op = OP_READ;
    req.id = readInt("Enter employee ID: ");
    cout << "Sending request..." << endl;
    if (!talk(pipe, req, resp)) { cout << "Connection error" << endl; return; }
    if (resp.status == ST_NOT_FOUND) { cout << "No such employee" << endl; return; }
    if (resp.status != ST_OK) { cout << "Server error" << endl; return; }

    printEmployee(resp.emp);

    waitEnter("Press Enter to FINISH access to the record...");
    req.op = OP_END;
    talk(pipe, req, resp);
}

// ---------- main ----------

// Запуск:  Client.exe            - сервер на этом же компьютере
//          Client.exe SERVERPC   - сервер на компьютере с именем SERVERPC (или его IP)
int main(int argc, char* argv[])
{
    string server = ".";            // "." = этот компьютер
    if (argc > 1) server = argv[1];
    string pipeName = "\\\\" + server + "\\pipe\\" + PIPE_SHORT_NAME;

    HANDLE pipe;
    while (true)
    {
        pipe = CreateFileA(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE,
            0, NULL, OPEN_EXISTING, 0, NULL);
        if (pipe != INVALID_HANDLE_VALUE) break;

        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY)
            WaitNamedPipeA(pipeName.c_str(), 5000);   // все экземпляры заняты - ждём
        else
        {
            cout << "Cannot connect to " << pipeName << ", error " << err << endl;
            system("pause");
            return 1;
        }
    }

    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, NULL, NULL);

    while (true)
    {
        cout << "\n1 - modify record\n2 - read record\n0 - exit" << endl;
        int choice = readInt("Your choice: ");
        if (choice == 1) modifyRecord(pipe);
        else if (choice == 2) readRecord(pipe);
        else if (choice == 0) break;
        else cout << "Wrong choice" << endl;
    }

    Request req;
    memset(&req, 0, sizeof(req));
    req.op = OP_EXIT;
    DWORD n;
    WriteFile(pipe, &req, sizeof(req), &n, NULL);
    CloseHandle(pipe);
    return 0;
}