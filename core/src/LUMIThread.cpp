#include "LUMIThread.h"
#include "LUMIErrorCode.h"
#include <iostream>

namespace LUMI {

// thread entry routine
void* Thread::ThreadEntryHook()
{
	int wait[] = { THREAD_SYSMSG_EXIT, THREAD_SYSMSG_ATTACH, THREAD_SYSMSG_DETACH };
	ThreadQueMsg *got;
	size_t waitNum = sizeof(wait) / sizeof(wait[0]);
	
	while (1)
	{
		got = internalWaitMsg(wait, waitNum, 0x7fffffff);
		if (got == nullptr)
			continue;
		
		// 线程退出消息
		if (got->mMsgID == THREAD_SYSMSG_EXIT)
		{
			setState(THREAD_STATE_DEAD);
			for (auto i = 1; i < THREAD_MSG_NUM; ++i)
			{
				mMsgQ[i].wait = false;
				while (!mMsgQ[i].ready.empty()) {
					delete (mMsgQ[i].ready.front());
					mMsgQ[i].ready.pop_front();
				}
			}
			got->MsgDoneAndFree();
			return 0;
		}
		else if (got->mMsgID == THREAD_SYSMSG_ATTACH)
		{
			PFNThreadEntry jobEntry = ((ThreadJob*)got->mMsgData)->jobEntry;
			void* jobUserData = ((ThreadJob*)got->mMsgData)->jobUserData;
			
			setState(THREAD_STATE_RUN);
			got->MsgDoneAndFree();
			
			jobEntry(jobUserData);
			
			setState(THREAD_STATE_END);
		}
		else if (got->mMsgID == THREAD_SYSMSG_DETACH)
		{
			setState(THREAD_STATE_IDLE);
			
			for (auto i = 1 + THREAD_SYSMSG_NUM; i < THREAD_MSG_NUM; ++i)
			{
				mMsgQ[i].wait = false;
				while (!mMsgQ[i].ready.empty()) {
					mMsgQ[i].ready.front()->MsgDoneAndFree();
					mMsgQ[i].ready.pop_front();
				}
			}
			
			got->MsgDoneAndFree();
		}
	}
	return nullptr;
}

Thread* Thread::create(const char *name)
{
	Thread* thr = nullptr;

	if (name != nullptr)
		thr = new (std::nothrow) Thread(name);
	else
		thr = new (std::nothrow) Thread();
	if (thr == nullptr)
		return nullptr;
	
	thr->mState = THREAD_STATE_IDLE;
	for (auto i = 1; i < THREAD_MSG_NUM; ++i)
	{
		thr->mMsgQ[i].wait = false;
	}
	
	thr->mThread = std::thread(&Thread::ThreadEntryHook, thr);
	thr->setThreadID(thr->mThread.get_id());
	thr->mThread.detach();
	
	return thr;
}

struct threadSyncEvent
{
	std::mutex lock;
	std::condition_variable cv;
	bool signaled = false;
};

static void threadSyncCb(void *userContext)
{
	threadSyncEvent* sync = (threadSyncEvent*)userContext;
	if (sync != nullptr)
	{
		std::unique_lock<std::mutex> lk(sync->lock);
		sync->signaled = true;
		sync->cv.notify_one();
	}
}

int Thread::release(Thread* t)
{
	ThreadQueMsg * exitMsg = nullptr;
	threadSyncEvent* ctx = nullptr;
	int ret = 0;
	
	if (t == nullptr)
		return -1;

	if (t->getState() != THREAD_STATE_IDLE)
		return -1;
	
	do
	{
		ctx = new (std::nothrow) threadSyncEvent();
		if (ctx == nullptr)
		{
			ret = -1;
			break;
		}
		
		exitMsg = new (std::nothrow) ThreadQueMsg(THREAD_SYSMSG_EXIT, nullptr, nullptr, threadSyncCb, (void*)ctx);
		if (exitMsg == nullptr)
		{
			ret = -2;
			break;
		}
		
		if ((ret = t->internalPostMsg(exitMsg)) != 0)
			break;
		
		std::unique_lock<std::mutex> lk(ctx->lock);
		ctx->cv.wait(lk, [&ctx]() { return ctx->signaled; });

		delete ctx;
		delete t;
	} while (0);
	
	if (ret != 0)
	{
		if (ctx != nullptr)
			delete ctx;
		if (exitMsg != nullptr)
			delete exitMsg;
	}

	return ret;
}

static void ThreadJobRelease(void *context)
{
	ThreadJob* job = (ThreadJob*)context;
	delete job;
}

int Thread::run(PFNThreadEntry entry, void *udata)
{
	int ret = 0;
	ThreadJob* job = nullptr;
	ThreadQueMsg* attachMsg = nullptr;
	threadSyncEvent* ctx = nullptr;
	if (getState() != THREAD_STATE_IDLE)
		return -1;
	
	do
	{
		ctx = new threadSyncEvent;
		if (ctx == nullptr)
		{
			ret = -1;
			break;
		}
		
		job = new ThreadJob(entry, udata);
		if (job == nullptr)
		{
			ret = -2;
			break;
		}
		
		attachMsg = new (std::nothrow) ThreadQueMsg(THREAD_SYSMSG_ATTACH, (void*)job, ThreadJobRelease, threadSyncCb, (void*)ctx);
		if (attachMsg == nullptr)
		{
			ret = -2;
			break;
		}
		
		if ((ret = internalPostMsg(attachMsg)) != 0)
			break;
		
		std::unique_lock<std::mutex> lk(ctx->lock);
		ctx->cv.wait(lk, [&ctx]() { return ctx->signaled; });

		delete ctx;
	} while (0);
	
	if (ret != 0)
	{
		if (ctx != nullptr)
			delete ctx;
		if (attachMsg != nullptr)
			delete attachMsg;
		else if (job != nullptr)
			delete job;
	}

	return ret;
}

int Thread::stop()
{
	ThreadQueMsg* detachMsg = nullptr;
	threadSyncEvent* detachSyncEvt = nullptr;
	int ret = 0;
	
	if (getState() == THREAD_STATE_IDLE)
		return -1;
	
	do
	{
		detachSyncEvt = new (std::nothrow) threadSyncEvent();
		if (detachSyncEvt == nullptr)
		{
			ret = -1;
			break;
		}
		
		detachMsg = new (std::nothrow) ThreadQueMsg(THREAD_SYSMSG_DETACH, nullptr, nullptr, threadSyncCb, (void*)detachSyncEvt);
		if (detachMsg == nullptr)
		{
			ret = -2;
			break;
		}
		
		if ((ret = internalPostMsg(detachMsg)) != 0)
			break;
		
		std::unique_lock<std::mutex> lk(detachSyncEvt->lock);
		detachSyncEvt->cv.wait(lk, [&detachSyncEvt]() { return detachSyncEvt->signaled; });

		delete detachSyncEvt;
	} while(0);
	
	if (ret != 0)
	{
		if (detachSyncEvt != nullptr)
			delete detachSyncEvt;
		if (detachMsg != nullptr)
			delete detachMsg;
	}

	return ret;
}

ThreadQueMsg* Thread::internalWaitMsg(int wait[], size_t waitNum, int waitTimeout)
{
	auto hasMsg = [&]() -> bool {
		for (size_t i = 0; i < waitNum; ++i)
		{
			if (!mMsgQ[wait[i]].ready.empty())
				return true;
		}
		return false;
	};

	std::unique_lock<std::mutex> lock(mLock);
	for (size_t i = 0; i < waitNum; ++i)
		mMsgQ[wait[i]].wait = true;

	const bool ready = (waitTimeout < 0)
		? (mWaitForMsg.wait(lock, [&]() { return hasMsg(); }), true)
		: mWaitForMsg.wait_for(lock, std::chrono::seconds(waitTimeout), [&]() { return hasMsg(); });

	for (size_t i = 0; i < waitNum; ++i)
		mMsgQ[wait[i]].wait = false;

	if (!ready)
		return nullptr;

	for (size_t i = 0; i < waitNum; ++i)
	{
		if (!mMsgQ[wait[i]].ready.empty())
		{
			ThreadQueMsg* got = mMsgQ[wait[i]].ready.front();
			mMsgQ[wait[i]].ready.pop_front();
			return got;
		}
	}

	return nullptr;
}

ThreadQueMsg* Thread::waitMsg(int msg[], size_t msgNum, int timeout)
{
	ThreadQueMsg* got;
	int wait[THREAD_USRMSG_NUM];
	
	if (getState() != THREAD_STATE_RUN)
		return nullptr;
	
	//
	if (std::this_thread::get_id() != getThreadID())
	{
		return nullptr;
	}
	
	for (size_t i = 0; i < msgNum; ++i)
	{
		if (msg[i] < 1 || msg[i] > THREAD_USRMSG_NUM)
			return nullptr;
		wait[i] = msg[i] + THREAD_SYSMSG_NUM;
	}
	
	got = internalWaitMsg(wait, msgNum, timeout);
	if (got != nullptr)
		got->mMsgID -= THREAD_SYSMSG_NUM;

	return got;
}

int Thread::internalPostMsg(ThreadQueMsg* msg)
{
	int target = msg->mMsgID;

	if (target <= 0 || target >= THREAD_MSG_NUM)
		return -1;

	{
		std::lock_guard<std::mutex> lock(mLock);
		mMsgQ[target].ready.push_back(msg);
	}
	mWaitForMsg.notify_one();

	return 0;
}

int Thread::postMsg(ThreadQueMsg *msg)
{
	int ret = 0;

	if (getState() != THREAD_STATE_RUN)
		return -1;
	
	msg->mMsgID += THREAD_SYSMSG_NUM;
	ret = internalPostMsg(msg);
	if (ret != 0)
		msg->mMsgID -= THREAD_SYSMSG_NUM;
	
	return ret;
}

Thread* ThreadPool::allocFromPool(const char *name, PFNThreadEntry entry, void *udata)
{
	Thread* newThread = nullptr;
	if (name == nullptr)
		name = "NoName";

	mPoolMutex.lock();
	if (!mFreeQue.empty())
	{
		newThread = mFreeQue.front();
		mFreeQue.pop_front();
	}
	else
	{
		newThread = Thread::create(name);
		if (newThread == nullptr)
		{
			mPoolMutex.unlock();
			return nullptr;
		}
	}
	mBusyQue.push_back(newThread);
	mPoolMutex.unlock();
	
	if (newThread->run(entry, udata) != 0)
	{
		Thread::release(newThread);
		newThread = nullptr;
	}
	
	return newThread;
}

int ThreadPool::freeToPool(Thread* t)
{
	if (t == nullptr)
		return -1;
	
	t->stop();
	
	mPoolMutex.lock();
	for (auto iter = mBusyQue.begin(); iter != mBusyQue.end(); ++iter)
	{
		if (*iter == t)
		{
			mBusyQue.erase(iter);
			mFreeQue.push_back(t);
			break;
		}
	}
	mPoolMutex.unlock();

	return 0;
}

Thread* ThreadPool::getSelfThreadByPool()
{
	Thread* th = nullptr;
	std::thread::id id = std::this_thread::get_id();

	mPoolMutex.lock();
	for (auto v : mBusyQue)
	{
		if (v->getThreadID() == id)
		{
			th = v;
			break;
		}
	}
	mPoolMutex.unlock();
	
	return th;
}

std::mutex insMutex;
ThreadPool* ThreadPool::mPoolInstance = nullptr;

ThreadPool* ThreadPool::getInstance(){
	if(mPoolInstance == nullptr){
		std::unique_lock<std::mutex> lock(insMutex);
		if(mPoolInstance == nullptr){
			auto temp = new(std::nothrow) ThreadPool();
			mPoolInstance = temp;
		}
	}

	return mPoolInstance;
}

ThreadPool::~ThreadPool()
{
	while (!mFreeQue.empty())
	{
		auto t = mFreeQue.front();
		t->stop();
		mFreeQue.pop_front();
	}
}

#define SESSION_BEGIN	1
#define SESSION_END		2
#define SESSION_EXIT	3
static ThreadPool* g_TestPool = nullptr;
static int test_thread_pool_Proc(void *udata)
{
	int wait[] =
	{
		SESSION_BEGIN,
		SESSION_END,
		SESSION_EXIT,
	};
	ThreadQueMsg* got = nullptr;
	size_t waitNum = sizeof(wait) / sizeof(wait[0]);
	Thread* self = g_TestPool->getSelfThreadByPool();
	
	while (1)
	{
		got = self->waitMsg(wait, waitNum, 0x7fffffff);
		if (got == nullptr)
			continue;
		
		switch (got->mMsgID) {
			case SESSION_BEGIN:
			{
				std::string* hi = (std::string*)(got->mMsgData);
				if (hi != nullptr)
					std::cout << *hi << std::endl;
			}
			break;
				
			case SESSION_END:
			{
				;
			}
			break;
				
			case SESSION_EXIT:
			{
				;
			}
			break;
				
			default:
				break;
		}
	}

	return 0;
}

static void msgRelease(void *context)
{
	if (context != nullptr)
	{
		std::string* msg = (std::string*)context;
		if (msg != nullptr)
		{
			std::cout << *msg << std::endl;
			delete msg;
		}
	}
}

static void test_send_msg()
{
	Thread* t = g_TestPool->allocFromPool("test", test_thread_pool_Proc, nullptr);
	
	// 发个消息玩玩
	std::string* sayHello = new std::string("你好啊，小伙子");
	ThreadQueMsg* msg = new ThreadQueMsg(SESSION_BEGIN, (void*)sayHello, msgRelease, nullptr, nullptr);
	t->postMsg(msg);

	std::this_thread::sleep_for(std::chrono::seconds(1000));
}

void test_thread_pool()
{
	g_TestPool = ThreadPool::getInstance();
	test_send_msg();
}

}
