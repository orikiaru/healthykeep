#pragma once
#include "oi_http.h"
#include "oi_json.h"
#include <chrono>

#include <vector>

class ModelStreamSink;

class RecognitionProgress : public OI::Http::BodySource
{
	using Clock = std::chrono::steady_clock;
	std::string m_sPending = ": connected\n\n";
	size_t m_iOffset = 0;
	Clock::time_point m_stLastSend = Clock::now();
	Clock::time_point m_stPublished{};
	std::vector<std::weak_ptr<ModelStreamSink>> m_vUpstreams;
	bool m_bContinueOnDisconnect;
	bool m_bDone = false;
	int m_iRound = 0;
	uint32_t m_iOutputChunks = 0;
	void Event(const char* pName, const Json::Value& stValue);

  public:
	explicit RecognitionProgress(bool bContinueOnDisconnect = false)
	    : m_bContinueOnDisconnect(bContinueOnDisconnect)
	{
	}
	bool WorkCancelled() const
	{
		return !m_bContinueOnDisconnect && IsCancelled();
	}
	void Parsing();
	void Round(int iRound);
	void Attach(const std::shared_ptr<ModelStreamSink>& pSink);
	void Output();
	void CheckActivity();
	void Compare();
	void Complete(const Json::Value& stResult);
	void Fail(int iCode, const std::string& sMessage);
	int32_t Read(std::span<char> vBuffer, size_t& iSize) override;
};

class ModelStreamSink : public OI::Http::BodySink
{
	std::shared_ptr<RecognitionProgress> m_pProgress;
	std::string m_sLine;
	std::string m_sEvent;
	size_t m_iBytes = 0;
	bool m_bDone = false;
	bool m_bSse = false;
	using Clock = std::chrono::steady_clock;
	Clock::time_point m_stActivity = Clock::now();
	bool m_bIdle = false;
	int32_t Dispatch();

  public:
	explicit ModelStreamSink(std::shared_ptr<RecognitionProgress> pProgress)
	    : m_pProgress(std::move(pProgress))
	{
	}
	std::string sRaw;
	std::string sAnswer;
	void CheckActivity(bool bCancelled);
	bool Idle() const
	{
		return m_bIdle;
	}
	bool Complete() const
	{
		return m_bDone;
	}
	int32_t Write(std::string_view sBytes) override;
};
