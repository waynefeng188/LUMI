//
//  BizDefine.h
//  LUMI
//
//  Created by wayne on 2020/4/30.
//  Copyright © 2020 xbfeng. All rights reserved.
//

#ifndef BizDefine_h
#define BizDefine_h

#include "rbuffer.h"
#include "LUMIAPI.h"
#include <mutex>
#include <condition_variable>

namespace LUMI {

struct SsbMsg
{
	std::string bizParam;
	SsbMsg(const std::string &params)
	: bizParam(params)
	{}
};

struct SessionBeginMsg
{
	std::string bizParam;
	std::mutex lock;
	std::condition_variable cv;
	int retcode;

	SessionBeginMsg(const std::string &params)
	: bizParam(params)
	, retcode(0)
	{}
};
inline void SessionBeginMsgRelease(SessionBeginMsg* msg)
{
	if (msg != nullptr)
		delete msg;
}
inline void SessionBeginMsgDone(void* ctx)
{
	SessionBeginMsg* ssb = (SessionBeginMsg*)ctx;
	if (ssb != nullptr)
	{
		std::unique_lock<std::mutex> lk(ssb->lock);
		ssb->cv.notify_all();
	}
}

struct SessionEndMsg
{
	std::mutex lock;
	std::condition_variable cv;
	int retcode;
	SessionEndMsg()
	: retcode(0)
	{}
};
inline void SessionEndMsgRelease(SessionEndMsg* msg)
{
	if (msg != nullptr)
		delete msg;
}
inline void SessionEndMsgDone(void* ctx)
{
	SessionEndMsg* sse = (SessionEndMsg*)ctx;
	if (sse != nullptr)
	{
		std::unique_lock<std::mutex> lk(sse->lock);
		sse->cv.notify_all();
	}
}

inline void SsbMsg_Release(void* ctx)
{
	if (ctx != nullptr)
	{
		delete ((SsbMsg*)ctx);
	}
}

struct AudioWriteMsg
{
	rbuffer* audioData;
	DataStatus dataStatus;

	AudioWriteMsg(rbuffer* data, DataStatus ds)
	: audioData(data)
	, dataStatus(ds)
	{}
	
	~AudioWriteMsg()
	{
		if (audioData != nullptr)
			rbuffer_release(audioData);
	}
};

inline void AudioDataRelease(void *context)
{
	if (context != nullptr)
	{
		delete ((AudioWriteMsg*)context);
	}
}

struct TextPutMsg
{
	rbuffer* textData;
	DataStatus dataStatus;
	
	TextPutMsg(rbuffer* data, DataStatus ds)
	: textData(data)
	, dataStatus(ds)
	{}
	
	~TextPutMsg()
	{
		if (textData != nullptr)
			rbuffer_release(textData);
	}
};

inline void TextDataRelease(void *context)
{
	if (context != nullptr)
	{
		delete ((TextPutMsg*)context);
	}
}

struct SocketStatusNotifyMsg
{
	int status;
	int param0;
	int param1;
};

inline void SocketStatusNotifyMsg_Release(void* context)
{
	SocketStatusNotifyMsg* msg = (SocketStatusNotifyMsg*)context;
	if (msg != nullptr)
		delete msg;
}

struct AudioEncodedMsg
{
    int size;
    int stat;
};

inline void AudioEncodedMsg_Release(void* context)
{
	AudioEncodedMsg* msg = (AudioEncodedMsg*)context;
	if (msg != nullptr)
		delete msg;
}

struct WsResultMsg
{
	rbuffer* resultData;

	WsResultMsg(const char* data, int len)
	: resultData(nullptr)
	{
		if (data != nullptr && len > 0)
		{
			resultData = rbuffer_new(len);
			if (resultData != nullptr)
				rbuffer_write(resultData, data, len);
		}
	}

	~WsResultMsg()
	{
		if (resultData != nullptr)
			rbuffer_release(resultData);
	}
};

inline void WsResultMsg_Release(void* context)
{
	if (context != nullptr)
		delete ((WsResultMsg*)context);
}

}

#endif /* BizDefine_h */
