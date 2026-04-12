#ifndef __LUMI_API_H__
#define __LUMI_API_H__

#include <cstddef>
#include <functional>
#include <string>

namespace LUMI {

enum DataStatus {
    DS_BEGIN = 0,
    DS_CONTINUE = 1,
    DS_END = 2,
    DS_ONESHOT = 3,
};

enum ResultStatus {
    RS_INCOMPLETE = 0,
    RS_COMPLETE = 1,
};

enum EventType {
    EVT_RESULT = 0,
    EVT_ERROR = 1,
};

class EventData {
public:
    EventData() = default;
    EventData(const char* data, std::size_t len, ResultStatus rs)
        : mData(data ? data : ""), mResultStatus(rs) {
        if (data != nullptr && len > 0) {
            mData.assign(data, len);
        }
    }

    const char* getData() const { return mData.c_str(); }
    std::size_t getDataLen() const { return mData.size(); }
    ResultStatus getResultStatus() const { return mResultStatus; }

private:
    std::string mData;
    ResultStatus mResultStatus = RS_INCOMPLETE;
};

class Event {
public:
    Event() = default;

    static Event makeResult(const std::string& text, ResultStatus rs) {
        Event e;
        e.mType = EVT_RESULT;
        e.mData = EventData(text.data(), text.size(), rs);
        return e;
    }

    static Event makeError(int code, const std::string& desc) {
        Event e;
        e.mType = EVT_ERROR;
        e.mCode = code;
        e.mDescription = desc;
        return e;
    }

    EventType getEvtType() const { return mType; }
    int getCode() const { return mCode; }
    const std::string& getDescription() const { return mDescription; }
    const EventData& getEventData() const { return mData; }

private:
    EventType mType = EVT_RESULT;
    int mCode = 0;
    std::string mDescription;
    EventData mData;
};

typedef std::function<void(void* ctx, const Event& event)> LUMICallback;

enum BizType {
    BIZ_IAT_ONLINE = 0,
    BIZ_IAT_OFFLINE,
    BIZ_IGR_ONLINE,
    BIZ_TTS_ONLINE,
    BIZ_IVW_OFFLINE,
    BIZ_ISE_ONLINE,
    BIZ_REALTIME_IST_ONLINE,
    BIZ_MTTS_OFFLINE,
    BIZ_XTTS_OFFLINE,
    BIZ_IVW_ONLINE,
    BIZ_ESR_OFFLINE,
};

} // namespace LUMI

#endif // __LUMI_API_H__
