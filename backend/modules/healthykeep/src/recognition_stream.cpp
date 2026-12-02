#include "recognition_stream.h"
#include "oi_http_json.h"
#include <algorithm>
#include <cstring>

void RecognitionProgress::Event(const char* pName, const Json::Value& stValue)
{
	if (IsCancelled())
	{
		return;
	}
	Json::StreamWriterBuilder stWriter;
	stWriter["indentation"] = "";
	stWriter["emitUTF8"] = true;
	m_sPending += std::string("event: ") + pName + "\ndata: " + Json::writeString(stWriter, stValue) + "\n\n";
}

void RecognitionProgress::Parsing()
{
	Json::Value stState;
	stState["phase"] = "parsing";
	Event("progress", stState);
}

void RecognitionProgress::Round(int iRound)
{
	m_iRound = iRound;
	m_iOutputChunks = 0;
	m_stPublished = {};
	Json::Value stState;
	stState["round"] = iRound;
	stState["parallel"] = m_iRound == 2;
	stState["phase"] = "waiting";
	Event("progress", stState);
}

void RecognitionProgress::Attach(const std::shared_ptr<ModelStreamSink>& pSink)
{
	m_vUpstreams.push_back(pSink);
}

void RecognitionProgress::Output()
{
	const auto stNow = Clock::now();
	++m_iOutputChunks;
	if (stNow - m_stPublished < std::chrono::seconds(1))
	{
		return;
	}
	m_stPublished = stNow;
	Json::Value stState;
	stState["round"] = m_iRound;
	stState["parallel"] = m_iRound == 2;
	stState["phase"] = "output";
	stState["chunks"] = m_iOutputChunks;
	Event("progress", stState);
}

void RecognitionProgress::CheckActivity()
{
	for (const auto& pUpstream : m_vUpstreams)
	{
		if (auto pSink = pUpstream.lock())
		{
			pSink->CheckActivity(WorkCancelled());
		}
	}
}

void ModelStreamSink::CheckActivity(bool bCancelled)
{
	m_bIdle = Clock::now() - m_stActivity >= std::chrono::seconds(100);
	if (m_bIdle || bCancelled)
	{
		Cancel();
	}
}

void RecognitionProgress::Compare()
{
	m_vUpstreams.clear();
	Json::Value stState;
	stState["round"] = m_iRound;
	stState["parallel"] = m_iRound == 2;
	stState["phase"] = "compare";
	Event("progress", stState);
}

void RecognitionProgress::Complete(const Json::Value& stResult)
{
	Event("result", stResult);
	m_bDone = true;
}

void RecognitionProgress::Fail(int iCode, const std::string& sMessage)
{
	Json::Value stError;
	stError["status"] = iCode;
	stError["message"] = sMessage;
	stError["round"] = m_iRound;
	stError["parallel"] = m_iRound == 2;
	Event("error", stError);
	m_bDone = true;
}

int32_t RecognitionProgress::Read(std::span<char> vBuffer, size_t& iSize)
{
	iSize = 0;
	const auto stNow = Clock::now();
	if (m_sPending.empty())
	{
		if (m_bDone)
		{
			return OI_OK;
		}
		if (stNow - m_stLastSend < std::chrono::seconds(4))
		{
			return OI_ERR_BUSY;
		}
		m_sPending = ": heartbeat\n\n";
	}
	iSize = std::min(vBuffer.size(), m_sPending.size() - m_iOffset);
	std::memcpy(vBuffer.data(), m_sPending.data() + m_iOffset, iSize);
	m_iOffset += iSize;
	m_stLastSend = stNow;
	if (m_iOffset == m_sPending.size())
	{
		m_iOffset = 0;
		m_sPending.clear();
	}
	return OI_OK;
}

int32_t ModelStreamSink::Dispatch()
{
	if (m_sEvent.empty())
	{
		return OI_OK;
	}
	std::string sEvent;
	sEvent.swap(m_sEvent);
	if (sEvent == "[DONE]")
	{
		m_bDone = true;
		return OI_OK;
	}
	OI::Http::Message stMessage;
	stMessage.sBody = std::move(sEvent);
	stMessage.sContentType = "application/json";
	Json::Value stPacket;
	if (stMessage.GetJson(stPacket) != OI_OK || !stPacket.isObject() || !stPacket["choices"].isArray())
	{
		return OI_ERR_PROTOCOL;
	}
	if (stPacket["choices"].empty())
	{
		return OI_OK;
	}
	if (!stPacket["choices"][0].isObject() || !stPacket["choices"][0]["delta"].isObject())
	{
		return OI_ERR_PROTOCOL;
	}
	const auto& stDelta = stPacket["choices"][0]["delta"];
	const auto& stContent = stDelta["content"];
	if (stContent.isString())
	{
		sAnswer += stContent.asString();
	}
	if ((stContent.isString() && !stContent.asString().empty()) || (stDelta["reasoning_content"].isString() && !stDelta["reasoning_content"].asString().empty()))
	{
		m_stActivity = Clock::now();
		m_pProgress->Output();
	}
	return OI_OK;
}

int32_t ModelStreamSink::Write(std::string_view sBytes)
{
	if (m_pProgress->WorkCancelled() || sBytes.size() > 8 * 1024 * 1024 - m_iBytes)
	{
		return OI_ERR_PROTOCOL;
	}
	m_iBytes += sBytes.size();
	if (!m_bSse)
	{
		sRaw.append(sBytes);
		auto iFirst = sRaw.find_first_not_of(" \r\n\t");
		if (iFirst == std::string::npos || (sRaw[iFirst] != ':' && sRaw.compare(iFirst, 5, "data:") != 0 && sRaw.compare(iFirst, 6, "event:") != 0))
		{
			return OI_OK;
		}
		m_bSse = true;
		sBytes = sRaw;
	}
	while (!sBytes.empty())
	{
		const auto iEnd = sBytes.find('\n');
		m_sLine.append(sBytes.substr(0, iEnd));
		if (iEnd == sBytes.npos)
		{
			break;
		}
		sBytes.remove_prefix(iEnd + 1);
		if (m_sLine.ends_with('\r'))
		{
			m_sLine.pop_back();
		}
		if (m_sLine.empty())
		{
			if (Dispatch() != OI_OK)
			{
				return OI_ERR_PROTOCOL;
			}
		}
		else if (m_sLine.starts_with("data:"))
		{
			if (!m_sEvent.empty())
			{
				m_sEvent += '\n';
			}
			m_sEvent += m_sLine.substr(m_sLine.starts_with("data: ") ? 6 : 5);
		}
		m_sLine.clear();
	}
	sRaw.clear();
	return OI_OK;
}
