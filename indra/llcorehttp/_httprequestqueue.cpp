/**
 * @file _httprequestqueue.cpp
 * @brief
 *
 * $LicenseInfo:firstyear=2012&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2012, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "_httprequestqueue.h"

#include "_httpoperation.h"
#include "_mutex.h"

#include <chrono>
#if LL_WINDOWS
#include "llwin32headers.h"
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif


using namespace LLCoreInt;

namespace LLCore
{

HttpRequestQueue * HttpRequestQueue::sInstance(NULL);


HttpRequestQueue::HttpRequestQueue()
    : RefCounted(true),
      mQueueStopped(false)
{
#if LL_WINDOWS
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET)
    {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        int addr_len = sizeof(addr);
        u_long nonblock = 1;
        if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0 &&
            ::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addr_len) == 0 &&
            ::ioctlsocket(s, FIONBIO, &nonblock) == 0)
        {
            mWakeSocket = static_cast<uintptr_t>(s);
            mWakePort = addr.sin_port;
        }
        else
        {
            ::closesocket(s);
        }
    }
#else
    int s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s >= 0)
    {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        socklen_t addr_len = sizeof(addr);
        int flags = ::fcntl(s, F_GETFL, 0);
        if (flags >= 0 &&
            ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0 &&
            ::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0 &&
            ::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addr_len) == 0)
        {
            mWakeSocket = static_cast<uintptr_t>(s);
            mWakePort = addr.sin_port;
        }
        else
        {
            ::close(s);
        }
    }
#endif
}


HttpRequestQueue::~HttpRequestQueue()
{
    mQueue.clear();
    if (mWakeSocket != ~uintptr_t(0))
    {
#if LL_WINDOWS
        ::closesocket(static_cast<SOCKET>(mWakeSocket));
#else
        ::close(static_cast<int>(mWakeSocket));
#endif
        mWakeSocket = ~uintptr_t(0);
    }
}


void HttpRequestQueue::init()
{
    llassert_always(! sInstance);
    sInstance = new HttpRequestQueue();
}


void HttpRequestQueue::term()
{
    if (sInstance)
    {
        sInstance->release();
        sInstance = nullptr;
    }
}


HttpStatus HttpRequestQueue::addOp(const HttpRequestQueue::opPtr_t &op)
{
    bool wake(false);
    {
        HttpScopedLock lock(mQueueMutex);

        if (mQueueStopped)
        {
            // Return op and error to caller
            return HttpStatus(HttpStatus::LLCORE, HE_SHUTTING_DOWN);
        }
        wake = mQueue.empty();
        mQueue.push_back(op);
        mHasItems.store(true, std::memory_order_seq_cst);
    }
    if (wake)
    {
        mQueueCV.notify_all();
        notifyWakeSocket();
    }
    return HttpStatus();
}


HttpRequestQueue::opPtr_t HttpRequestQueue::fetchOp(bool wait)
{
    HttpOperation::ptr_t result;

    {
        HttpScopedLock lock(mQueueMutex);

        while (mQueue.empty())
        {
            mHasItems.store(false, std::memory_order_release);
            if (! wait || mQueueStopped)
                return HttpOperation::ptr_t();
            mQueueCV.wait(lock);
        }

        result = mQueue.front();
        mQueue.erase(mQueue.begin());
        mHasItems.store(!mQueue.empty(), std::memory_order_release);
    }

    // Caller also acquires the reference count
    return result;
}


void HttpRequestQueue::fetchAll(bool wait, OpContainer & ops)
{
    // Not valid putting something back on the queue...
    llassert_always(ops.empty());

    if (!wait && !mHasItems.load(std::memory_order_acquire))
    {
        return;
    }

    {
        HttpScopedLock lock(mQueueMutex);

        while (mQueue.empty())
        {
            mHasItems.store(false, std::memory_order_release);
            if (! wait || mQueueStopped)
                return;
            mQueueCV.wait(lock);
        }

        mQueue.swap(ops);
        mHasItems.store(false, std::memory_order_release);
    }

    // Caller also acquires the reference counts on each op.
    return;
}


void HttpRequestQueue::wakeAll()
{
    mQueueCV.notify_all();
    notifyWakeSocket();
}


bool HttpRequestQueue::stopQueue()
{
    {
        HttpScopedLock lock(mQueueMutex);

        if (!mQueueStopped)
        {
            mQueueStopped = true;
            mStopFlag.store(true, std::memory_order_seq_cst);
            wakeAll();
            return true;
        }
        wakeAll();
        return false;
    }
}

void HttpRequestQueue::notifyWakeSocket()
{
    if (!mSelectWaiting.exchange(false, std::memory_order_seq_cst))
    {
        return;
    }
    if (mWakeSocket == ~uintptr_t(0) || mWakePort == 0)
    {
        return;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = mWakePort;
    const char byte = 1;
#if LL_WINDOWS
    ::sendto(static_cast<SOCKET>(mWakeSocket), &byte, 1, 0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
#else
    ::sendto(static_cast<int>(mWakeSocket), &byte, 1, 0, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
#endif
}

void HttpRequestQueue::drainWakeSocket()
{
    if (mWakeSocket == ~uintptr_t(0))
    {
        return;
    }
    char buf[64];
#if LL_WINDOWS
    while (::recv(static_cast<SOCKET>(mWakeSocket), buf, sizeof(buf), 0) > 0) {}
#else
    while (::recv(static_cast<int>(mWakeSocket), buf, sizeof(buf), 0) > 0) {}
#endif
}

void HttpRequestQueue::waitForRequestMs(long wait_ms)
{
    if (wait_ms <= 0 || mHasItems.load(std::memory_order_acquire) || mStopFlag.load(std::memory_order_acquire))
    {
        return;
    }
    HttpScopedLock lock(mQueueMutex);
    if (!mQueue.empty() || mQueueStopped)
    {
        return;
    }
    mQueueCV.wait_for(lock, std::chrono::milliseconds(wait_ms));
}


} // end namespace LLCore
