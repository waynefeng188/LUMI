
#include "business/BizCommon.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"
#include <cstring>
#include <iostream>

#if WIN32

#else
HMODULE LoadLibraryA(const char* file)
{
	std::string normalized_file = file;
	int pos = -1;
	pos = normalized_file.rfind('.', -1);
	if (normalized_file.substr(pos, -1) != ".so")
	{
		normalized_file = normalized_file.substr(0, pos) + ".so";
	}
	HMODULE handle = dlopen(normalized_file.c_str(), RTLD_LAZY);
	if (char* err = (char *)dlerror())
	{
		if (err)
		{
			printf("load dll %s with err %s\n", normalized_file.c_str(), err);
		}
		//assert(0 && "dll open err");
		return 0;
	}
	return handle;
}

void* GetProcAddress(HMODULE handle, const char* procAddress)
{
	void* p = dlsym(handle, procAddress);
	char *errp = (char *)dlerror();
	if (errp)
	{
		return 0;
	}
	return p;
}

void FreeLibrary(HMODULE handle)
{
	dlclose(handle);
}

#endif //WIN32

size_t get_file_size(const char* file)
{
	size_t size = 0;
#ifdef _WIN64
	struct __stat64 si;
#endif
	if (file != 0)
	{
#ifdef _WIN64
		int ret = ::_stat64(file, &si);
		if (ret == 0)
			size = si.st_size;
#else
		FILE * pTest = fopen(file, "r");
		if (pTest != NULL)
		{
			fseek(pTest, 0, SEEK_END);
			size = ftell(pTest);
			fclose(pTest);
		}
		else
		{
			size = 0;
		}
#endif

	}
	return size;
}

namespace LUMI {

	BizBase* BizBase::BizFactory(BizType bizType, const std::string& bizParams, int& errorCode, LUMICallback cb, void* cbContext)
	{
		int ret = 0;
		BizBase* pBaseBiz = nullptr;

		switch (bizType) {
	// #ifdef LUMI_IVW_OFFLINE_ENABLE			
	// 		case LUMI::BIZ_IVW_OFFLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) IvwOfflineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
	// #endif
			
	// 		case LUMI::BIZ_IVW_ONLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) IvwOnlineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
				
			case LUMI::BIZ_TTS_ONLINE:
				{
					pBaseBiz = new (std::nothrow) TtsOnlineBiz(bizParams, cb, cbContext);
				}
				break;

	// #ifdef LUMI_ESR_OFFLINE_ENABLE
	// 		case LUMI::BIZ_ESR_OFFLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) EsrOfflineBiz(bizParams, cb, cbContext);
	// 				break;
	// 			}
	// #endif
				
	// #ifdef LUMI_XTTS_ENABLE		
	// 		case LUMI::BIZ_XTTS_OFFLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) XttsOfflineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
	// #endif

	// #ifdef LUMI_MTTS_ENABLE
	// 		case LUMI::BIZ_MTTS_OFFLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) MttsOfflineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
	// #endif
	// 		case LUMI::BIZ_REALTIME_IST_ONLINE:
	// 			{
	// 				;
	// 			}
	// 			break;
				
	// 		case LUMI::BIZ_IGR_ONLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) IgrOnlineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
				
	// 		case LUMI::BIZ_ISE_ONLINE:
	// 			{
	// 				pBaseBiz = new (std::nothrow) IseOnlineBiz(bizParams, cb, cbContext);
	// 			}
	// 			break;
				
			default:
				break;
		}
		
		if (pBaseBiz != nullptr)
		{
			ret = pBaseBiz->startBiz();
			if (ret != LUMI_SUCCESS)
			{
				delete pBaseBiz;
				pBaseBiz = nullptr;
			}
		}
		else
			ret = LUMI_ERROR_OUT_OF_MEMORY;
		
		errorCode = ret;
		
		return pBaseBiz;
	}

	BizBase::BizBase(BizType t, const std::string& bizParams, LUMICallback cb, void* cbContext)
	: mParams(bizParams)
	, mType(t)
	, mpUserCallback(cb)
	, mpUserContext(cbContext)
	{}

	static const char* getTypeString(BizType bizType)
	{
		const char* str = nullptr;
		
		switch (bizType) {
		case BIZ_IAT_ONLINE:
			str = "cisr1";
			break;

		case BIZ_IAT_OFFLINE:
			str = "cofl1";
			break;
				
			case BIZ_IGR_ONLINE:
				str = "cigr1";
				break;
				
			case BIZ_TTS_ONLINE:
				str = "ctts1";
				break;
				
			case BIZ_IVW_OFFLINE:
				str = "civw2";
				break;
				
			case BIZ_ISE_ONLINE:
				str = "cise1";
				break;
				
			case BIZ_REALTIME_IST_ONLINE:
				str = "cist1";
				break;

			case BIZ_MTTS_OFFLINE:
				str = "cmtts1";
				break;
			
			case BIZ_XTTS_OFFLINE:
				str = "cxtts1";
				break;	
				
			case BIZ_IVW_ONLINE:
				str = "civw1";
				break;

			case BIZ_ESR_OFFLINE:
				str = "cesr1";
				break;
				
			default:
				break;
		}
		
		return str;
	}

	int BizBase::sessionBegin()
	{
		// 生成csid
		char csid[65] = {0};
		sprintf(csid, "%p", (void*)this);
		mCsid = getTypeString(mType);
		mCsid.append(csid);

		return 0;
	}

	int BizBase::startBiz()
	{
		return sessionBegin();
	}

	int BizBase::stopBiz()
	{
		return sessionEnd();
	}

}
