//
//  BizBase.h
//  LUMI
//
//  Created by wayne on 2020/4/20.
//  Copyright © 2020 wayne. All rights reserved.
//

#ifndef __LUMI_BIZ_BASE_H__
#define __LUMI_BIZ_BASE_H__

#include <string>
#include "LUMIAPI.h"
#if WIN32
#include <Windows.h>
#else
#include <unistd.h>
#include <dlfcn.h>
#include <string.h>  
#define HANDLE 				void*
#define HMODULE	            void*


HMODULE LoadLibraryA(const char* file);
void* GetProcAddress(HMODULE handle, const char* procAddress);
void FreeLibrary(HMODULE handle);

#endif //WIN32

size_t get_file_size(const char* file);


namespace LUMI {

	class BizBase
	{
	public:
		static BizBase* BizFactory(LUMI::BizType bizType, const std::string& bizParams, int& errorCode, LUMICallback cb, void* cbContext);
		virtual int sessionBegin();
		virtual int writeData(DataStatus ds, const void* data, size_t dataLen, const char* dataParams=nullptr, unsigned int dataChannel=0)=0;
		virtual int sessionEnd()=0;
		virtual int registerCallback(LUMICallback fn, void* cb)=0;
	    int startBiz();
		int stopBiz();
		
		virtual ~BizBase(){}
		BizBase(BizType t, const std::string& bizParams, LUMICallback cb, void* cbContext);
		
		inline const std::string& getCsid() const
		{
			return mCsid;
		}
		
	protected:
		std::string mCsid;
	    std::string mParams;
		//
		BizType mType;
	    //
	    LUMICallback mpUserCallback;
	    void* mpUserContext;
	};

}

#endif // __LUMI_BIZ_BASE_H__
