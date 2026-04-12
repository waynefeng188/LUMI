
#ifndef IatOnlineImpl_h
#define IatOnlineImpl_h

#include <list>
#include <string>
#include <vector>
#include "rbuffer.h"
#include "BizBase.h"
#define IAT_ONLINE_MSG_SSB			1
#define IAT_ONLINE_MSG_AUDIO_WRITE	2
#define IAT_ONLINE_MSG_SSE			3
#define IAT_ONLINE_MSG_SOC_STATUS	4
#define IAT_ONLINE_MSG_EXIT			5
#define IAT_ONLINE_MSG_AUDIO_ENCODE 6
#define IAT_ONLINE_MSG_RESULT       7
#define IAT_ONLINE_MSG_ERROR        8

class CWSClient;

namespace LUMI {

enum IatOnlineBizStatus
{
	IAT_ONLINE_BS_ORIGIN,
	IAT_ONLINE_BS_SESSION_BEGIN,
	IAT_ONLINE_BS_AUDIO_WRITE,
	IAT_ONLINE_BS_SESSION_END,
};

class Thread;
class AudioCodecEncoderBase;
class IatOnlineImpl
{
public:
	static IatOnlineImpl* create();
	IatOnlineImpl(LUMI::Thread* thread=nullptr);
	int sessionBegin(const std::string& params);
	int audioWrite(DataStatus ds, rbuffer* data);
	int sessionEnd();
	int getResult();
	LUMI::Thread* getWorkThread(){return mpWorkThread;}
	void setWorkThread(LUMI::Thread* t){mpWorkThread = t;}
	void registerCallback(LUMICallback fn, void* ctx);
	void processResult(rbuffer* data);
	void processError(int code, std::string desc);
	IatOnlineBizStatus getBizStatus(){return mBizStatus;}

	int getErrorCode(){return mErrorCode;}
	const std::string& getErrorDesc(){return mErrorDesc;}
	
	int checkIatParam(std::string& params);
    
    //
	void vadStateProc(int epsStat);
    void processEncodedAudio(int stat, int size);
    void sendAudio(DataStatus ds, rbuffer* data);

private:
	void setBizStatus(IatOnlineBizStatus bs){mBizStatus = bs;}
	std::string assembleAudioMessage(DataStatus ds, const std::string& base64data, bool useLLM);

private:
	CWSClient*		mpWsClient;
	ResultStatus	mResultStatus;
	std::string		mAPIKey;
	std::string		mAPISecret;
	std::string		mAppID;
	std::string		mServerURL;
	std::string 	mAccent;
	std::string 	mLanguage;
	std::string		mFormate;
	int				mPtt;
	int 			mNunum;
	
	int				mSpeexSize;

	int				mSampleRate;
	bool			mbVadEnable;
	unsigned int	mVadBos;
	unsigned int	mVadEos;
	int				mVadState;
	bool			mbNeedEncode;
	std::string		mAudioEncoding;
	int			    mAudioCodecQuality;
	AudioCodecEncoderBase* mpAudioEncoder;
    unsigned int    mCodecOneFrameLen;
    bool            mbIsFirstAudio;
    bool            mbIsLastAudio;
	bool			mbUseLLM;
	int				mAudioSeq;

	// 热词列表，在第一帧 JSON 中附加到 business/iat 节点
	std::vector<std::string> mHotWords;

	int				mErrorCode;
	std::string		mErrorDesc;
	IatOnlineBizStatus	mBizStatus;
	
	// buffer audio data
	std::list<rbuffer*> mAudioQue;
	// buffer result data
	LUMI::Thread* mpWorkThread;
	LUMICallback mpCallback;
	void* mpCallbackContext;
};

}

#endif /* IatOnlineImpl_h */
