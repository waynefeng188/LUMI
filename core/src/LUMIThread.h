//
//  LUMIThread.h
//  WsTest
//
//  Created by 储佳佳 on 2020/4/22.
//  Copyright © 2020 储佳佳. All rights reserved.
//

#ifndef __LUMI_THREAD_H__
#define __LUMI_THREAD_H__

#include <thread>
#include <string>
#include <mutex>
#include <queue>
#include <vector>
#include <list>
#include <condition_variable>
#include <chrono>
#include <atomic>

typedef int (*PFNThreadEntry)(void *);

enum ThreadSysMsg
{
	THREAD_SYSMSG_ATTACH = 1,
	THREAD_SYSMSG_DETACH,
	THREAD_SYSMSG_EXIT,
	THREAD_SYSMSG_NUM,
};
#define THREAD_USRMSG_NUM (64)
#define THREAD_MSG_NUM (THREAD_USRMSG_NUM + THREAD_SYSMSG_NUM + 1)

namespace LUMI{

typedef void (*PFNThreadMsgCallBack)(void *context);
struct threadMsgCallback
{
	PFNThreadMsgCallBack cbFunc;
	void *cbContext;
	threadMsgCallback(PFNThreadMsgCallBack cb = nullptr, void* ctx = nullptr)
	: cbFunc(cb)
	, cbContext(ctx)
	{}
};

struct ThreadQueMsg
{
	int mMsgID;
	void* mMsgData;
	threadMsgCallback mDoneHandler;
	threadMsgCallback mFreeHandler;
	
	void MsgDoneAndFree()
	{
		if (mDoneHandler.cbFunc != nullptr)
		{
			mDoneHandler.cbFunc(mDoneHandler.cbContext);
			mDoneHandler.cbFunc = nullptr;
		}
		if (mFreeHandler.cbFunc != nullptr)
		{
			mFreeHandler.cbFunc(mFreeHandler.cbContext);
			mFreeHandler.cbFunc = nullptr;
		}
		delete this;
	}
	
	ThreadQueMsg(int msgID, void* msgData, PFNThreadMsgCallBack freeHandler, PFNThreadMsgCallBack doneHandler, void* doneHandlerContext)
	: mMsgID(msgID)
	, mMsgData(msgData)
	{
		mDoneHandler.cbFunc = doneHandler;
		mDoneHandler.cbContext = doneHandlerContext;
		mFreeHandler.cbFunc = freeHandler;
		mFreeHandler.cbContext = msgData;
	}
};

struct ThreadJob
{
	PFNThreadEntry jobEntry;
	void* jobUserData;

	ThreadJob(PFNThreadEntry entry, void* data)
	: jobEntry(entry)
	, jobUserData(data)
	{}
};

class Thread
{
public:
	enum ThreadState
	{
		THREAD_STATE_IDLE = 0,
		THREAD_STATE_RUN,
		THREAD_STATE_END,
		THREAD_STATE_DEAD,
	};

public:
	std::thread::id getThreadID() {return mThreadID;}
	static Thread* create(const char *name);
	static int release(Thread* t);
	int run(PFNThreadEntry entry, void *udata);
	int stop();

	// 等待消息
	ThreadQueMsg* waitMsg(int wait[], size_t waitNum, int waitTimeout);
	// 往线程消息队列中放消息
	int postMsg(ThreadQueMsg* msg);
	void cancelMsg(int msgID);
	
public:
	// inline
	ThreadState getState() const { return mState.load(); }
	
private:
	ThreadQueMsg* internalWaitMsg(int wait[], size_t waitNum, int waitTimeout);
	int internalPostMsg(ThreadQueMsg* msg);
	void* ThreadEntryHook();
	void setState(ThreadState st){ mState.store(st); }
	Thread(const char* name): mThreadName(name){}
	Thread(){}
	void setThreadID(std::thread::id tid){mThreadID = tid;}

private:
	std::thread::id mThreadID;
	std::atomic<ThreadState> mState{THREAD_STATE_IDLE};
	std::thread mThread;
	std::mutex mLock;
	std::condition_variable mExitSyncEvt;
	std::mutex mExitSyncMutex;
	std::condition_variable mWaitForMsg;
	std::mutex mWaitForMsgMutex;
	std::string mThreadName;
	struct MsgQue {
		bool wait;
		std::list<ThreadQueMsg*> ready;
	} mMsgQ[THREAD_MSG_NUM];
};

class ThreadPool
{
public:
	static ThreadPool* getInstance();
	Thread* allocFromPool(const char *name, PFNThreadEntry entry, void *udata);
	int freeToPool(Thread* t);
	Thread* getSelfThreadByPool();

	ThreadPool(){};
	~ThreadPool();
private:
	std::list<Thread*> mBusyQue;
	std::list<Thread*> mFreeQue;
	std::mutex mPoolMutex;
	static ThreadPool* mPoolInstance;

};


// class threadPool{
// 	public:
// 		static threadPool& getInstance(){
// 			static threadPool instance;
// 			return instance;
// 		}

// 	void addTask(std::function<void()> task){
// 		std::unique_lock<std::mutex> lock(mMutex);
// 		mTaskQueue.push(task);
// 		mCondition.notify_one();
// 	}

// 	private:
// 		threadPool():mStop(false){
// 			int threadCount = std::thread::hardware_concurrency();
// 			for(int i=0;i<threadCount;++i){
// 				mThread.emplace_back([this](){
// 					while(true){
// 						std::function<void()> task;
// 						{
// 							std::unique_lock<std::mutex> lock(mMutex);
// 							mCondition.wait(lock,[this](){return !mTaskQueue.empty() || mStop;});
// 							if(mStop && mTaskQueue.empty()){
// 								return;
// 							}
// 							task = mTaskQueue.front();
// 							mTaskQueue.pop();
// 						}
// 						task();
// 					}
// 				});
// 			}
// 		}
// 	~threadPool(){
// 		{
// 			std::unique_lock<std::mutex> lock(mMutex);
// 			mStop = true;
// 		}
// 		mCondition.notify_all();
// 		for(auto & thread:mThread){
// 			thread.join();
// 		}
// 	}
// 	threadPool(const threadPool&) = delete;
// 	threadPool& operator=(const threadPool) = delete;
	
// 	private:
// 		std::vector<std::thread> mThread;
// 		std::queue<std::function<void()>> mTaskQueue;
// 		std::mutex mMutex;
// 		std::condition_variable mCondition;
// 		bool mStop;

// };


void test_thread_pool();

}

#endif /* __LUMI_THREAD_H__ */
