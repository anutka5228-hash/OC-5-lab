#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <iostream>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../common.h"

using namespace std;

string fileName;               // имя бинарного файла
vector<int> ids;               // ids[i] - ID сотрудника, лежащего в i-й записи файла
vector<SRWLOCK> recLocks;      // по одной блокировке "читатели/писатель" на каждую запись
CRITICAL_SECTION fileCs;       // чтобы два потока не трогали сам файл одновременно

// ---------- работа с файлом ----------

int findIndex(int id)
{
    for (size_t i = 0; i < ids.size(); i++)
        if (ids[i] == id) return (int)i;
    return -1;
}

bool readRecord(int idx, employee& e)
{
    EnterCriticalSection(&fileCs);
    bool ok = false;
    FILE* f = fopen(fileName.c_str(), "rb");
    if (f)
    {
        fseek(f, (long)(idx * sizeof(employee)), SEEK_SET);
        ok = fread(&e, sizeof(employee), 1, f) == 1;
        fclose(f);
    }
    LeaveCriticalSection(&fileCs);
    return ok;
}

bool writeRecord(int idx, const employee& e)
{
    EnterCriticalSection(&fileCs);
    bool ok = false;
    FILE* f = fopen(fileName.c_str(), "r+b");
    if (f)
    {
        fseek(f, (long)(idx * sizeof(employee)), SEEK_SET);
        ok = fwrite(&e, sizeof(employee), 1, f) == 1;
        fclose(f);
    }
    LeaveCriticalSection(&fileCs);
    return ok;
}

void printFile()
{
    EnterCriticalSection(&fileCs);
    FILE* f = fopen(fileName.c_str(), "rb");
    if (f)
    {
        employee e;
        while (fread(&e, sizeof(employee), 1, f) == 1)
            cout << e.num << "\t" << e.name << "\t" << e.hours << endl;
        fclose(f);
    }
    LeaveCriticalSection(&fileCs);
}

// ---------- поток, обслуживающий одного клиента ----------

DWORD WINAPI clientThread(LPVOID param)
{
    HANDLE pipe = (HANDLE)param;

    // ждём, пока клиент подключится к этому экземпляру канала
    BOOL connected = ConnectNamedPipe(pipe, NULL);
    if (!connected && GetLastError() != ERROR_PIPE_CONNECTED)
    {
        CloseHandle(pipe);
        return 1;
    }
    cout << "Client connected" << endl;

    int heldIdx = -1;        // запись, которую клиент сейчас "держит" (-1 - никакую)
    bool heldWrite = false;  // держит на запись или на чтение

    Request req;
    Response resp;
    DWORD n;

    while (ReadFile(pipe, &req, sizeof(req), &n, NULL) && n == sizeof(req))
    {
        if (req.op == OP_EXIT)
            break;

        memset(&resp, 0, sizeof(resp));
        resp.status = ST_OK;

        if (req.op == OP_READ || req.op == OP_WRITE)
        {
            int idx = findIndex(req.id);
            if (heldIdx != -1)
                resp.status = ST_ERROR;
            else if (idx < 0)
                resp.status = ST_NOT_FOUND;
            else
            {
                if (req.op == OP_WRITE)
                {
                    // эксклюзивный доступ: ждём, пока все читатели и писатели уйдут
                    AcquireSRWLockExclusive(&recLocks[idx]);
                    heldWrite = true;
                }
                else
                {
                    // общий доступ: могут читать сразу несколько клиентов
                    AcquireSRWLockShared(&recLocks[idx]);
                    heldWrite = false;
                }
                heldIdx = idx;
                readRecord(idx, resp.emp);
            }
        }
        else if (req.op == OP_SAVE)
        {
            if (heldIdx == -1 || !heldWrite)
                resp.status = ST_ERROR;
            else
            {
                req.emp.num = ids[heldIdx];   // ID менять нельзя - он ключ
                writeRecord(heldIdx, req.emp);
            }
        }
        else if (req.op == OP_END)
        {
            if (heldIdx == -1)
                resp.status = ST_ERROR;
            else
            {
                if (heldWrite) ReleaseSRWLockExclusive(&recLocks[heldIdx]);
                else           ReleaseSRWLockShared(&recLocks[heldIdx]);
                heldIdx = -1;
            }
        }
        else
            resp.status = ST_ERROR;

        WriteFile(pipe, &resp, sizeof(resp), &n, NULL);
    }

    // если клиент "упал", не отпустив запись - отпускаем сами
    if (heldIdx != -1)
    {
        if (heldWrite) ReleaseSRWLockExclusive(&recLocks[heldIdx]);
        else           ReleaseSRWLockShared(&recLocks[heldIdx]);
    }

    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
    cout << "Client disconnected" << endl;
    return 0;
}

// ---------- main ----------

int main()
{
    InitializeCriticalSection(&fileCs);

    // 1.1 создаём файл
    cout << "Enter file name: ";
    cin >> fileName;

    int count;
    cout << "Number of employees: ";
    cin >> count;

    FILE* f = fopen(fileName.c_str(), "wb");
    if (!f)
    {
        cout << "Cannot create file" << endl;
        return 1;
    }
    for (int i = 0; i < count; i++)
    {
        employee e;
        memset(&e, 0, sizeof(e));
        string name;
        cout << "Employee " << i + 1 << " (id name hours): ";
        cin >> e.num >> name >> e.hours;
        strncpy(e.name, name.c_str(), 9);   // 9 символов + завершающий 0
        if (findIndex(e.num) != -1)
        {
            cout << "This id already exists, try again" << endl;
            i--;
            continue;
        }
        ids.push_back(e.num);
        fwrite(&e, sizeof(e), 1, f);
    }
    fclose(f);

    // 1.2 выводим файл
    cout << "\nFile contents:" << endl;
    printFile();

    // подготовка блокировок записей
    recLocks.resize(ids.size());
    for (size_t i = 0; i < recLocks.size(); i++)
        InitializeSRWLock(&recLocks[i]);

    // 1.3 сколько клиентов
    int clients;
    cout << "\nNumber of clients: ";
    cin >> clients;
    int launch;
    cout << "Start clients on this computer automatically? (1 - yes, 0 - no, they will connect from other computers): ";
    cin >> launch;

    // Права на канал для всех (иначе клиент с другого компьютера не сможет писать в канал)
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, NULL, FALSE);   // пустой DACL = доступ всем
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = &sd;
    sa.bInheritHandle = FALSE;

    // создаём по одному экземпляру канала на каждого клиента
    string pipeName = string("\\\\.\\pipe\\") + PIPE_SHORT_NAME;
    vector<HANDLE> threads(clients);
    for (int i = 0; i < clients; i++)
    {
        HANDLE pipe = CreateNamedPipeA(
            pipeName.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            clients,                 // макс. число экземпляров
            sizeof(Response) * 4,    // буфер на отправку
            sizeof(Request) * 4,     // буфер на приём
            0,
            &sa);
        if (pipe == INVALID_HANDLE_VALUE)
        {
            cout << "CreateNamedPipe failed, error " << GetLastError() << endl;
            return 1;
        }
        threads[i] = CreateThread(NULL, 0, clientThread, pipe, 0, NULL);
    }

    // запускаем процессы-клиенты (каждый в своём окне консоли)
    if (launch == 1)
    {
        for (int i = 0; i < clients; i++)
        {
            char cmd[] = "Client.exe";
            STARTUPINFOA si;
            PROCESS_INFORMATION pi;
            ZeroMemory(&si, sizeof(si));
            si.cb = sizeof(si);
            if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi))
            {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            else
                cout << "Cannot start Client.exe, error " << GetLastError() << endl;
        }
    }

    // ждём завершения всех клиентов
    WaitForMultipleObjects(clients, threads.data(), TRUE, INFINITE);
    for (int i = 0; i < clients; i++)
        CloseHandle(threads[i]);

    // 1.5 выводим изменённый файл
    cout << "\nModified file:" << endl;
    printFile();

    // 1.6 завершаемся по команде
    cout << "\nType 'exit' to finish: ";
    string cmd;
    while (cin >> cmd && cmd != "exit") {}

    DeleteCriticalSection(&fileCs);
    return 0;
}