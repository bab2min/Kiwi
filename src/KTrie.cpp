#include <functional>
#include <numeric>
#include <kiwi/Types.h>
#include <kiwi/TemplateUtils.hpp>
#include <kiwi/Utils.h>
#include <kiwi/TagUtils.h>
#include "ArchAvailable.h"
#include "KTrie.h"
#include "FeatureTestor.h"
#include "FrozenTrie.hpp"

using namespace std;
using namespace kiwi;

namespace kiwi
{
	template<class... Args>
	inline bool appendNewNode(Vector<KGraphNode>& nodes, Vector<pair<uint32_t, uint32_t>>& endPosMap, size_t startPos, size_t endPos, Args&&... args)
	{
		static constexpr uint32_t npos = -1;

		if (endPosMap[startPos].first == endPosMap[startPos].second)
		{
			return false;
		}

		size_t newId = nodes.size();
		nodes.emplace_back(startPos, endPos, forward<Args>(args)...);
		auto& nnode = nodes.back();

		nnode.prev = newId - endPosMap[startPos].first;
		if (nnode.endPos >= endPosMap.size()) return true;

		if (endPosMap[nnode.endPos].first == endPosMap[nnode.endPos].second)
		{
			endPosMap[nnode.endPos].first = newId;
			endPosMap[nnode.endPos].second = newId + 1;
		}
		else
		{
			nodes[endPosMap[nnode.endPos].second - 1].sibling = newId - (endPosMap[nnode.endPos].second - 1);
			endPosMap[nnode.endPos].second = newId + 1;
		}
		return true;
	}

	template<bool typoTolerant, bool continualTypoTolerant, bool lengtheningTypoTolerant>
	struct FormCandidate
	{
		const Form* form = nullptr;
		float cost = 0;
		uint32_t start = 0;
		uint32_t typoId = 0;
		uint32_t end = 0; // only used in continual typo tolerant mode
		uint32_t numSpaces = 0;

		FormCandidate(const Form* _form = nullptr,
			float _cost = 0,
			uint32_t _start = 0,
			uint32_t _typoId = 0,
			uint32_t _end = 0,
			uint32_t _numSpaces = 0,
			uint32_t = 0)
			: form{ _form },
			cost{ _cost },
			start{ _start },
			typoId{ _typoId },
			end{ _end },
			numSpaces{ _numSpaces }
		{
		}

		size_t getStartPos(size_t) const
		{
			return start;
		}

		size_t getEndPos(size_t currentPos) const
		{
			return end ? end : currentPos;
		}

		float getTypoCost() const
		{
			return cost;
		}

		uint32_t getTypoId() const
		{
			return typoId;
		}

		size_t getFormSizeWithTypos(const size_t* typoPtrs) const
		{
			return typoPtrs[typoId + 1] - typoPtrs[typoId] + numSpaces;
		}

		bool operator==(const Form* f) const
		{
			return form == f;
		}
	};

	template<>
	struct FormCandidate<false, false, false>
	{
		const Form* form = nullptr;

		FormCandidate(const Form* _form = nullptr, float = 0, uint32_t = 0, uint32_t = 0, uint32_t = 0, uint32_t = 0, uint32_t = 0)
			: form{ _form }
		{
		}

		size_t getStartPos(size_t currentPos) const
		{
			return currentPos - form->sizeWithoutSpace();
		}

		size_t getEndPos(size_t currentPos) const
		{
			return currentPos;
		}

		float getTypoCost() const
		{
			return 0;
		}

		uint32_t getTypoId() const
		{
			return 0;
		}

		size_t getFormSizeWithTypos(const size_t*) const
		{
			return form->form.size();
		}

		bool operator==(const Form* f) const
		{
			return form == f;
		}
	};

	template<bool typoTolerant, bool continualTypoTolerant>
	struct FormCandidate<typoTolerant, continualTypoTolerant, true> : public FormCandidate<typoTolerant, continualTypoTolerant, false>
	{
		using BaseType = FormCandidate<typoTolerant, continualTypoTolerant, false>;
		uint32_t lengthenedSize = 0;

		FormCandidate(const Form* _form = nullptr,
			float _cost = 0,
			uint32_t _start = 0,
			uint32_t _typoId = 0,
			uint32_t _end = 0,
			uint32_t _numSpaces = 0,
			uint32_t _lengthenedSize = 0)
			: FormCandidate<typoTolerant, continualTypoTolerant, false>{ _form, _cost, _start, _typoId, _end, _numSpaces, _lengthenedSize },
			lengthenedSize{ _lengthenedSize }
		{}

		size_t getFormSizeWithTypos(const size_t* typoPtrs) const
		{
			return BaseType::getFormSizeWithTypos(typoPtrs) + lengthenedSize;
		}
	};

	template<bool typoTolerant>
	const Form& getForm(const Form* foundCand, const Form* formBase)
	{
		if (typoTolerant)
		{
			auto tCand = reinterpret_cast<const TypoForm*>(foundCand);
			return tCand->form(formBase);
		}
		else
		{
			return *foundCand;
		}
	}

	template<bool typoTolerant, bool continualTypoTolerant, bool lengtheningTypoTolerant>
	bool insertCandidates(
		Vector<FormCandidate<typoTolerant, continualTypoTolerant, lengtheningTypoTolerant>>& candidates,
		const Form* foundCand,
		const Form* formBase,
		const size_t* typoPtrs,
		U16StringView str,
		const Vector<uint32_t>& nonSpaces,
		Dialect allowedDialect,
		uint32_t startPosition = 0,
		uint32_t endPosition = 0,
		float cost = 0,
		uint32_t lengthenedSize = 0
	)
	{
		static constexpr size_t posMultiplier = continualTypoTolerant ? 4 : 1;
		if (typoTolerant)
		{
			auto tCand = reinterpret_cast<const TypoForm*>(foundCand);
			if (find(candidates.begin(), candidates.end(), &tCand->form(formBase)) != candidates.end()) return false;

			while (1)
			{
				const auto typoFormSize = typoPtrs[tCand->typoId + 1] - typoPtrs[tCand->typoId] + lengthenedSize;
				auto cand = &tCand->form(formBase);
				if (FeatureTestor::isMatched(&str[0], &str[nonSpaces[nonSpaces.size() - typoFormSize]], tCand->leftCond)
					&& FeatureTestor::isMatchedApprox(&str[0], &str[nonSpaces[nonSpaces.size() - typoFormSize]], cand->vowel, cand->polar)
					&& isDialectAllowed(cand->dialect, allowedDialect)
					&& isDialectAllowed(tCand->dialect, allowedDialect))
				{
					candidates.emplace_back(cand,
						tCand->score() + cost,
						startPosition ? startPosition : ((nonSpaces.size() - typoFormSize) * posMultiplier),
						tCand->typoId,
						endPosition,
						tCand->numSpaces,
						lengthenedSize);
				}
				if (tCand[0].hash() != tCand[1].hash()) break;
				++tCand;
			}
		}
		else
		{
			if (find(candidates.begin(), candidates.end(), foundCand) != candidates.end()) return false;

			while (1)
			{
				if (FeatureTestor::isMatchedApprox(&str[0], &str[nonSpaces[nonSpaces.size() + foundCand->numSpaces - foundCand->form.size()]], foundCand->vowel, foundCand->polar)
					&& isDialectAllowed(foundCand->dialect, allowedDialect))
				{
					candidates.emplace_back(foundCand);
				}
				// quotedHa Form은 따옴표 뒤에서만 따로 꺼내 쓰므로 건너뛴다
				const Form* next = foundCand + 1 + foundCand->hasQuotedHaForm;
				if (foundCand->formHash != next->formHash) break;
				foundCand = next;
			}
		}
		return true;
	}

	inline void removeUnconnected(Vector<KGraphNode>& ret, const Vector<KGraphNode>& graph, const Vector<std::pair<uint32_t, uint32_t>>& endPosMap)
	{
		thread_local Vector<uint8_t> connectedList;
		thread_local Deque<uint32_t> updateList;
		thread_local Vector<size_t> sortedIndices;
		connectedList.clear();
		connectedList.resize(graph.size());
		updateList.clear();
		updateList.emplace_back(graph.size() - 1);
		connectedList[graph.size() - 1] = 1;

		while (!updateList.empty())
		{
			const auto id = updateList.front();
			updateList.pop_front();
			const auto& node = graph[id];
			const auto scanStart = endPosMap[node.startPos].first, scanEnd = endPosMap[node.startPos].second;
			for (auto i = scanStart; i < scanEnd; ++i)
			{
				if (graph[i].endPos != node.startPos) continue;
				if (connectedList[i]) continue;
				updateList.emplace_back(i);
				connectedList[i] = 1;
			}
		}

		sortedIndices.resize(graph.size() * 2);
		iota(sortedIndices.begin(), sortedIndices.begin() + graph.size(), 0);
		stable_sort(sortedIndices.begin(), sortedIndices.begin() + graph.size(), [&](size_t a, size_t b)
		{ 
			if (connectedList[a] != connectedList[b]) return connectedList[a] > connectedList[b];
			return graph[a].endPos < graph[b].endPos; 
		});
		size_t* invertedIndices = sortedIndices.data() + graph.size();
		for (size_t i = 0; i < graph.size(); ++i)
		{
			invertedIndices[sortedIndices[i]] = i;
		}

		const size_t connectedCnt = accumulate(connectedList.begin(), connectedList.end(), 0);
		ret.reserve(connectedCnt);
		for (size_t i = 0; i < connectedCnt; ++i)
		{
			const auto idx = sortedIndices[i];
			ret.emplace_back(graph[idx]);
			auto& newNode = ret.back();
			if (newNode.prev)
			{
				const auto newAbsolutePrev = invertedIndices[idx - newNode.prev];
				newNode.prev = i - newAbsolutePrev;
			}

			if (newNode.sibling)
			{
				const auto newAbsoluteSibling = invertedIndices[idx + newNode.sibling];
				if (newAbsoluteSibling >= connectedCnt) newNode.sibling = 0;
				else newNode.sibling = newAbsoluteSibling - i;
			}
		}
	}

	// nonSpaces idx 데이터로부터 글자 수 + 공백 블록 수를 계산한다.
	template<class It>
	inline size_t countChrWithNormalizedSpace(It first, It last)
	{
		size_t n = std::distance(first, last);
		auto prevIdx = *first++;
		for (; first != last; ++first)
		{
			if (*first != prevIdx + 1) ++n;
			prevIdx = *first;
		}
		return n;
	}

	// 공백 문자의 위치가 형태소의 공백 위치와 불일치하는 개수를 센다.
	inline size_t countSpaceErrors(const KString& form, const uint32_t* spaceIdxFirst, const uint32_t* spaceIdxLast)
	{
		size_t n = 0;
		size_t spaceOffset = 0;
		const size_t size = std::distance(spaceIdxFirst, spaceIdxLast);
		for (size_t i = 1; i < size; ++i)
		{
			const bool hasSpace = spaceIdxFirst[i] - spaceIdxFirst[i - 1] > 1;
			if (hasSpace && form[i + spaceOffset] != u' ') ++n;
			spaceOffset += form[i + spaceOffset] == u' ' ? 1 : 0;
		}
		return n;
	}

	// onset: ㅇ=11, ㅎ=18
	inline char16_t overrideOnset(char16_t c, const int onset = 11)
	{
		if (!isHangulSyllable(c)) return 0;
		const int vowel = (c - 0xAC00) / 28 % 21;
		const int coda = (c - 0xAC00) % 28;
		return 0xAC00 + onset * 28 * 21 + vowel * 28 + coda;
	}

	// 받침 + 초성 ㅇ이 연철된 경우
	struct ContinualIeungDecomposer
	{
		static constexpr size_t boundaryId = 1;
		char16_t onsetToCoda(char16_t c)
		{
			static constexpr char16_t onsetToCoda[] = {
				0x11A8, // ㄱ
				0x11A9, // ㄲ
				0x11AB, // ㄴ
				0x11AE, // ㄷ
				0, // ㄸ
				0x11AF, // ㄹ
				0x11B7, // ㅁ
				0x11B8, // ㅂ
				0, // ㅃ
				0x11BA, // ㅅ
				0x11BB, // ㅆ
				0, // ㅇ
				0x11BD, // ㅈ
				0, // ㅉ
				0x11BE, // ㅊ
				0x11BF, // ㅋ
				0x11C0, // ㅌ
				0x11C1, // ㅍ
				0x11C2, // ㅎ
			};

			if (isHangulSyllable(c))
			{
				int onset = (c - 0xAC00) / 28 / 21;
				return onsetToCoda[onset];
			}

			switch (c)
			{
			case u'ㄱ': return 0x11A8;
			case u'ㄲ': return 0x11A9;
			case u'ㄴ': return 0x11AB;
			case u'ㄷ': return 0x11AE;
			case u'ㄹ': return 0x11AF;
			case u'ㅁ': return 0x11B7;
			case u'ㅂ': return 0x11B8;
			case u'ㅅ': return 0x11BA;
			case u'ㅆ': return 0x11BB;
			case u'ㅈ': return 0x11BD;
			case u'ㅊ': return 0x11BE;
			case u'ㅋ': return 0x11BF;
			case u'ㅌ': return 0x11C0;
			case u'ㅍ': return 0x11C1;
			case u'ㅎ': return 0x11C2;
			default: return 0;
			}

			return 0;
		}

		char16_t dropRightSyllable(char16_t c)
		{
			return overrideOnset(c, 11);
		}
	};

	// 받침 + 초성 ㅎ이 연철된 경우
	struct ContinualHieutDecomposer
	{
		static constexpr size_t boundaryId = 2;
		char16_t onsetToCoda(char16_t c)
		{
			static constexpr char16_t onsetToCoda[] = {
				0, // ㄱ
				0, // ㄲ
				0x11AB, // ㄴ
				0, // ㄷ
				0, // ㄸ
				0x11AF, // ㄹ
				0x11B7, // ㅁ
				0, // ㅂ
				0, // ㅃ
				0x11BA, // ㅅ
				0, // ㅆ
				0, // ㅇ
				0, // ㅈ
				0, // ㅉ
				0x11BD, // ㅊ->ㅈ
				0x11A8, // ㅋ->ㄱ
				0x11AE, // ㅌ->ㄷ
				0x11B8, // ㅍ->ㅂ
				0, // ㅎ
			};

			if (isHangulSyllable(c))
			{
				int onset = (c - 0xAC00) / 28 / 21;
				return onsetToCoda[onset];
			}
			return 0;
		}

		char16_t dropRightSyllable(char16_t c)
		{
			return overrideOnset(c, 18);
		}
	};

	// 받침 ㅎ + ㅎ이 아닌 초성이 연철된 경우
	struct ContinualCodaDecomposer
	{
		static constexpr size_t boundaryId = 3;
		char16_t onsetToCoda(char16_t c)
		{
			static constexpr char16_t onsetToCoda[] = {
				0, // ㄱ
				0, // ㄲ
				0, // ㄴ
				0, // ㄷ
				0, // ㄸ
				0, // ㄹ
				0, // ㅁ
				0, // ㅂ
				0, // ㅃ
				0, // ㅅ
				0, // ㅆ
				0, // ㅇ
				0, // ㅈ
				0, // ㅉ
				0x11C2, // ㅊ->ㅎ
				0x11C2, // ㅋ->ㅎ
				0x11C2, // ㅌ->ㅎ
				0x11C2, // ㅍ->ㅎ
				0, // ㅎ
			};

			if (isHangulSyllable(c))
			{
				int onset = (c - 0xAC00) / 28 / 21;
				return onsetToCoda[onset];
			}
			return 0;
		}

		char16_t dropRightSyllable(char16_t c)
		{
			const int onset = (c - 0xAC00) / 28 / 21;
			const int vowel = (c - 0xAC00) / 28 % 21;
			const int coda = (c - 0xAC00) % 28;
			static constexpr char16_t onsetMap[] = {
				0, // ㄱ
				0, // ㄲ
				0, // ㄴ
				0, // ㄷ
				0, // ㄸ
				0, // ㄹ
				0, // ㅁ
				0, // ㅂ
				0, // ㅃ
				0, // ㅅ
				0, // ㅆ
				0, // ㅇ
				0, // ㅈ
				0, // ㅉ
				12, // ㅊ->ㅈ
				0, // ㅋ->ㄱ
				3, // ㅌ->ㄷ
				7, // ㅍ->ㅂ
				0, // ㅎ
			};
			return 0xAC00 + (onsetMap[onset] * 21 + vowel) * 28 + coda;
		}
	};

	template<ArchType arch, class Decomposer, bool typoTolerant, bool continualTypoTolerant, bool lengtheningTypoTolerant>
	inline void insertContinualTypoNode(
		Vector<FormCandidate<typoTolerant, continualTypoTolerant, lengtheningTypoTolerant>>& candidates,
		Vector<pair<size_t, const utils::FrozenTrie<kchar_t, const Form*>::Node*>>& continualTypoRightNodes,
		Decomposer decomposer,
		float continualTypoCost,
		char16_t c,
		const Form* formBase,
		const size_t* typoPtrs,
		const utils::FrozenTrie<kchar_t, const Form*>& trie,
		U16StringView str,
		const Vector<uint32_t>& nonSpaces,
		const utils::FrozenTrie<kchar_t, const Form*>::Node* curNode,
		Dialect allowedDialect
	)
	{
		if (!continualTypoTolerant) return;
		static constexpr size_t posMultiplier = continualTypoTolerant ? 4 : 1;

		const char16_t codaFromContinual = decomposer.onsetToCoda(c),
			droppedSyllable = decomposer.dropRightSyllable(c);
		if (!codaFromContinual || !droppedSyllable) return;

		const auto boundary = (nonSpaces.size() - 1) * posMultiplier + Decomposer::boundaryId;
		bool inserted = false;
		auto* contNode = curNode->template nextOpt<arch>(trie, codaFromContinual);
		while (!contNode)
		{
			curNode = curNode->fail();
			if (!curNode) break;
			contNode = curNode->template nextOpt<arch>(trie, codaFromContinual);
		}

		if (!contNode) return;

		for (auto submatcher = contNode; submatcher; submatcher = submatcher->fail())
		{
			const Form* cand = submatcher->val(trie);
			if (!cand) break;
			else if (!trie.hasSubmatch(cand))
			{
				if (getForm<typoTolerant>(cand, formBase).form.size() <= 1) break;
				inserted = true;
				if (!insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect, 0, boundary, continualTypoCost / 2)) break;
			}
		}

		if (!inserted) return;

		if (auto* dropNode = trie.root()->template nextOpt<arch>(trie, droppedSyllable))
		{
			continualTypoRightNodes.emplace_back(boundary, dropNode);
		}
	}
}

inline bool isDiscontinuous(POSTag prevTag, POSTag curTag, ScriptType prevScript, ScriptType curScript)
{
	if ((prevTag == POSTag::sl || prevTag == POSTag::sh || prevTag == POSTag::sw) &&
		(curTag == POSTag::sl || curTag == POSTag::sh || curTag == POSTag::sw))
	{
		return prevScript != curScript;
	}
	return prevTag != curTag;
}

using TrieNode = typename utils::FrozenTrie<kchar_t, const Form*>::Node;

template<bool lengtheningTypoTolerant>
struct LengtheningTypoNodes
{
	int getLengtheningTypoNodes() const // dummy
	{
		return 0;
	}
};

template<>
struct LengtheningTypoNodes<true>
{
	Vector<pair<size_t, const TrieNode*>> lengtheningTypoNodes;

	const Vector<pair<size_t, const TrieNode*>>& getLengtheningTypoNodes() const
	{
		return lengtheningTypoNodes;
	}
};

template<bool lengtheningTypoTolerant>
struct FormCandidate2
{
	const Form* form = nullptr;

	FormCandidate2(const Form* _form = nullptr, size_t _lengtheningSize = 0)
		: form{ _form }
	{
	}

	size_t getStartPos(size_t currentPos) const
	{
		return currentPos - form->sizeWithoutSpace();
	}

	size_t getEndPos(size_t currentPos) const
	{
		return currentPos;
	}

	size_t getFormSizeWithTypos(const size_t*) const
	{
		return form->form.size();
	}

	bool operator==(const Form* f) const
	{
		return form == f;
	}

	float getTypoCost(float lengtheningTypoCost) const
	{
		return 0;
	}
};

template<>
struct FormCandidate2<true>
{
	const Form* form = nullptr;
	size_t lengtheningSize = 0;

	FormCandidate2(const Form* _form = nullptr, size_t _lengtheningSize = 0)
		: form{ _form }, lengtheningSize{ _lengtheningSize }
	{
	}

	size_t getStartPos(size_t currentPos) const
	{
		return currentPos - form->sizeWithoutSpace() - lengtheningSize;
	}

	size_t getEndPos(size_t currentPos) const
	{
		return currentPos;
	}

	size_t getFormSizeWithTypos(const size_t*) const
	{
		return form->form.size();
	}

	bool operator==(const Form* f) const
	{
		return form == f;
	}

	float getTypoCost(float lengtheningTypoCost) const
	{
		return lengtheningSize > 0 ? lengtheningTypoCost * (3 + lengtheningSize) : 0;
	}
};

template<bool lengtheningTypoTolerant>
struct SearchState : public LengtheningTypoNodes<lengtheningTypoTolerant>
{
	const TrieNode* node;
	float accumulatedCost;
	uint32_t minFormLen;
	int32_t startPosOffset;
	uint32_t specialStartNsPos;
	uint32_t unkFormStartNsPos;
	uint32_t lastSpaceBoundaryNsPos;
	char32_t lastChr;
	uint16_t startContinualTypoIdx;

	SearchState(
		const TrieNode* _node = nullptr,
		float _accumulatedCost = 0,
		uint32_t _minFormLen = 0,
		int32_t _startPosOffset = 0,
		uint32_t _specialStartNsPos = 0,
		uint32_t _unkFormStartPos = 0,
		uint32_t _lastSpaceBoundaryNsPos = 0,
		char32_t _lastChr = 0,
		uint16_t _startContinualTypoIdx = 0
		)
		:
		node{ _node },
		accumulatedCost{ _accumulatedCost },
		minFormLen{ _minFormLen },
		startPosOffset{ _startPosOffset },
		specialStartNsPos{ _specialStartNsPos },
		unkFormStartNsPos{ _unkFormStartPos },
		lastSpaceBoundaryNsPos{ _lastSpaceBoundaryNsPos },
		lastChr{ _lastChr },
		startContinualTypoIdx{ _startContinualTypoIdx }
	{
	}
};

// Trie 노드에는 공백을 뺀 형태가 같은 Form 묶음(formHash가 같은 연속 구간)의 첫 Form만 들어 있다
template<class Fn>
inline void forEachFormIgnoringSpace(const Form* f, Fn&& fn)
{
	while (1)
	{
		fn(f);
		const Form* next = f + 1 + f->hasQuotedHaForm;
		if (f->formHash != next->formHash) break;
		f = next;
	}
}

class Splitter
{
public:
	inline static thread_local Vector<pair<uint32_t, uint32_t>> endPosMap;
	inline static thread_local Vector<pair<uint32_t, uint32_t>> pretokenizedSpans;
	inline static thread_local Vector<tuple<size_t, uint32_t, POSTag>> matchedPatterns; // end, length, type
	inline static thread_local Vector<uint32_t> nsToPos, posToNs;
	inline static thread_local Vector<KGraphNode> out;
	inline static thread_local Vector<TypoGraphNode> typoGraph;
	inline static thread_local Vector<Vector<SearchState<false>>> _searchStates;
	inline static thread_local Vector<FormCandidate2<false>> _candidates;
	// 자모 편집 오타 후보 (끝, 시작, 형태). 위치는 공백을 뺀 위치이고 (끝, 시작, 형태) 순으로 정렬됨
	inline static thread_local Vector<tuple<uint32_t, uint32_t, const Form*>> fuzzyCands;
	// 끝 위치별 fuzzyCands의 [first, second). 노드로 넣고 나면 empty(first = second)로 둠
	inline static thread_local Vector<pair<uint32_t, uint32_t>> fuzzyRange;

	const Form* formBase;
	const size_t* typoPtrs;
	Match matchOptions;
	Dialect allowedDialect;
	size_t maxUnkFormSize;
	size_t maxUnkFormSizeFollowedByJClass;
	size_t spaceTolerance;
	float typoThreshold;
	const PretokenizedSpanGroup::Span* nextPretokenizedPattern;
	const PretokenizedSpanGroup::Span* lastPretokenizedPattern;

	U16StringView rawStr;
	size_t posMultiplierBit = 0;
	float lengtheningTypoCost = 0;
	float fuzzyTypoCost = INFINITY;
	bool fuzzyRealWordErrors = false;
	size_t fuzzyMinJamo = 3;

	void init(
		const Form* formBase,
		const size_t* typoPtrs,
		Match matchOptions,
		Dialect allowedDialect,
		size_t maxUnkFormSize,
		size_t maxUnkFormSizeFollowedByJClass,
		size_t spaceTolerance,
		float typoThreshold
	)
	{
		endPosMap.clear();
		pretokenizedSpans.clear();
		matchedPatterns.clear();
		nsToPos.clear();
		posToNs.clear();
		out.clear();
		typoGraph.clear();
		fuzzyCands.clear();
		fuzzyRange.clear();

		this->formBase = formBase;
		this->typoPtrs = typoPtrs;
		this->matchOptions = matchOptions;
		this->allowedDialect = allowedDialect;
		this->maxUnkFormSize = maxUnkFormSize;
		this->maxUnkFormSizeFollowedByJClass = maxUnkFormSizeFollowedByJClass;
		this->spaceTolerance = spaceTolerance;
		this->typoThreshold = typoThreshold;
	}

	size_t preparePattern(
		U16StringView str,
		size_t startOffset,
		const PretokenizedSpanGroup::Span*& pretokenizedFirst,
		const PretokenizedSpanGroup::Span* pretokenizedLast
	)
	{
		nsToPos.reserve(str.size());
		posToNs.reserve(str.size());
		nextPretokenizedPattern = pretokenizedFirst;
		lastPretokenizedPattern = pretokenizedLast;
		size_t n = 0;
		size_t continuousNonSpaceCount = 0;
		POSTag lastChrType = POSTag::unknown;
		for (; n < str.size(); ++n)
		{
			// Pretokenized 매칭
			if (pretokenizedFirst < pretokenizedLast && pretokenizedFirst->begin == n + startOffset)
			{
				const size_t length = pretokenizedFirst->end - pretokenizedFirst->begin;
				n += length - 1;
				pretokenizedSpans.emplace_back(pretokenizedFirst->begin - startOffset, pretokenizedFirst->end - startOffset);
				pretokenizedFirst++;
				continue;
			}

			// 패턴 매칭
			{
				auto [matchedLength, matchedType] = matchPattern(n ? str[n - 1] : u' ', str.data() + n, str.data() + str.size(), matchOptions);
				if (matchedType != POSTag::unknown)
				{
					matchedPatterns.emplace_back(n + matchedLength, matchedLength, matchedType);
					n += matchedLength - 1;
					continue;
				}
			}

			char16_t c = str[n];
			char32_t c32 = c;
			if (isHighSurrogate(c32) && n + 1 < str.size())
			{
				c32 = mergeSurrogate(c32, str[n + 1]);
			}

			const POSTag chrType = identifySpecialChr(c32);
			if (chrType == POSTag::unknown)
			{
				continuousNonSpaceCount = 0;
			}
			else
			{
				continuousNonSpaceCount++;
			}

			// 문장 종결 지점이 나타나거나 Graph가 너무 길어지면 공백 문자에서 중단
			if (chrType == POSTag::unknown && n >= (lastChrType == POSTag::sf ? 4 : 4096))
			{
				if ((!isSpace(str[n - 3]) && !isSpace(str[n - 2])) || n >= 8192)
				{
					break;
				}
			}
			else if (continuousNonSpaceCount >= 1024)
			{
				break;
			}
			
			if (c32 >= 0x10000) ++n;
			lastChrType = chrType;
		}

		for (size_t i = 0; i < n; ++i)
		{
			if (!isSpace(str[i]))
			{
				posToNs.emplace_back(nsToPos.size());
				nsToPos.emplace_back(i);
				if (isHighSurrogate(str[i]) && i + 1 < n)
				{
					posToNs.emplace_back(nsToPos.size());
					nsToPos.emplace_back(++i);
				}
			}
			else
			{
				posToNs.emplace_back(nsToPos.size());
			}
		}
		posToNs.emplace_back(nsToPos.size());
		sort(matchedPatterns.begin(), matchedPatterns.end());
		return n;
	}

	size_t log2Ceil(size_t n)
	{
		if (n <= 1) return 0;
		size_t log = 0;
		n--;
		while (n > 0)
		{
			n >>= 1;
			log++;
		}
		return log;
	}

	void buildTypoGraph(
		U16StringView str,
		const PreparedTypoTransformer* typoTransformer
	)
	{
		rawStr = str;
		size_t maxContinualTypoIdx = 0;
		if (typoTransformer)
		{
			typoTransformer->generateGraph(str, typoGraph, allowedDialect, pretokenizedSpans.data(), pretokenizedSpans.data() + pretokenizedSpans.size(), &maxContinualTypoIdx);
		}
		else
		{
			typoGraph.emplace_back(str.substr(0, 0), 0);
			typoGraph.emplace_back(str, str.size(), 0, 1);
		}
		posMultiplierBit = log2Ceil(maxContinualTypoIdx);
		lengtheningTypoCost = typoTransformer ? typoTransformer->getLengtheningTypoCost() : INFINITY;
		fuzzyTypoCost = typoTransformer ? typoTransformer->getFuzzyTypoCost() : INFINITY;
		fuzzyRealWordErrors = typoTransformer && typoTransformer->getFuzzyRealWordErrors();
		fuzzyMinJamo = typoTransformer ? typoTransformer->getFuzzyMinJamo() : 3;

		endPosMap.resize((nsToPos.size() << posMultiplierBit) + 1, make_pair(-1, -1));
		endPosMap[0] = make_pair(0, 1);
		out.emplace_back();
	}

	/**
	 * 원문의 한글 구간 [시작, 끝)과 자모 편집 한 번으로 같아지는 사전 형태를 fuzzyCands에 모은다.
	 * 편집: 한 음절의 초성 또는 중성 치환, 종성 치환, 음절 뒤 종성 삽입, 종성 삭제. 자모가 fuzzyMinJamo개 미만인 형태는 편집하지 않는다.
	 */
	template<ArchType arch>
	void findFuzzyForms(const utils::FrozenTrie<kchar_t, const Form*>& trie)
	{
		using Node = utils::FrozenTrie<kchar_t, const Form*>::Node;
		const auto oneJamoApart = [&](char16_t a, char16_t b)
		{
			if (a == b) return false;
			if (isHangulCoda(a) && isHangulCoda(b)) return true;
			if (!isHangulSyllable(a) || !isHangulSyllable(b)) return false;
			const int x = a - 0xAC00, y = b - 0xAC00;
			return (x / 588 == y / 588) != (x % 588 / 28 == y % 588 / 28);
		};
		const auto jamoCount = [](const KString& f)
		{
			size_t n = 0;
			for (auto c : f) n += isHangulSyllable(c) ? 2 : 1;
			return n;
		};

		// 패턴(URL 등)과 미리 분석된 구간 안에서는 찾지 않는다
		const size_t n = rawStr.size();
		Vector<uint8_t> usable(n);
		for (size_t i = 0; i < n; ++i) usable[i] = isHangulSyllable(rawStr[i]) || isHangulCoda(rawStr[i]);
		for (auto& [end, length, type] : matchedPatterns) fill(usable.begin() + (end - length), usable.begin() + end, 0);
		for (auto& [b, e] : pretokenizedSpans) fill(usable.begin() + b, usable.begin() + e, 0);

		size_t start = 0;
		const function<void(const Node*, size_t, bool)> walk = [&](const Node* node, size_t j, bool edited)
		{
			if (edited)
			{
				const Form* f = node->val(trie);
				if (trie.hasMatch(f) && jamoCount(f->form) >= fuzzyMinJamo) fuzzyCands.emplace_back(posToNs[j], posToNs[start], f);
			}
			const bool hasInput = j < n && usable[j];
			if (hasInput)
			{
				if (auto* next = node->template nextOpt<arch>(trie, rawStr[j])) walk(next, j + 1, edited);
			}
			if (edited) return;
			const bool codaInsertable = isHangulSyllable(rawStr[j - 1]) && !(hasInput && isHangulCoda(rawStr[j]));
			trie.forEachChild(node, [&](kchar_t k, const Node* child)
			{
				if (hasInput && oneJamoApart(rawStr[j], k)) walk(child, j + 1, true);
				else if (codaInsertable && isHangulCoda(k)) walk(child, j, true);
			});
			if (hasInput && isHangulCoda(rawStr[j])) walk(node, j + 1, true);
		};
		for (start = 0; start < n; ++start)
		{
			if (!usable[start] || !isHangulSyllable(rawStr[start])) continue;
			// 첫 글자는 치환만 할 수 있다(삽입·삭제는 종성에만 하므로)
			trie.forEachChild(trie.root(), [&](kchar_t k, const Node* child)
			{
				if (k == rawStr[start]) walk(child, start + 1, false);
				else if (oneJamoApart(rawStr[start], k)) walk(child, start + 1, true);
			});
		}

		sort(fuzzyCands.begin(), fuzzyCands.end());
		fuzzyCands.erase(unique(fuzzyCands.begin(), fuzzyCands.end()), fuzzyCands.end());
		// realWordErrors가 false인 경우에는 
		// 원문 구간이 그 자체로 사전 형태인 후보를 제외하여 탐색 범위를 축소
		if (!fuzzyRealWordErrors)
		{
			Vector<pair<uint32_t, uint32_t>> exact; // (끝, 시작)
			for (size_t b = 0; b < n; ++b)
			{
				if (!usable[b]) continue;
				auto* node = trie.root();
				for (size_t j = b; j < n && usable[j] && node; ++j)
				{
					node = node->template nextOpt<arch>(trie, rawStr[j]);
					if (node && trie.hasMatch(node->val(trie))) exact.emplace_back(posToNs[j + 1], posToNs[b]);
				}
			}
			sort(exact.begin(), exact.end());
			fuzzyCands.erase(remove_if(fuzzyCands.begin(), fuzzyCands.end(), [&](const auto& c)
			{
				return binary_search(exact.begin(), exact.end(), make_pair(get<0>(c), get<1>(c)));
			}), fuzzyCands.end());
		}
		fuzzyRange.assign(nsToPos.size() + 1, make_pair(0, 0));
		for (uint32_t i = 0; i < fuzzyCands.size(); ++i)
		{
			auto& r = fuzzyRange[get<0>(fuzzyCands[i])];
			if (r.first == r.second) r.first = i;
			r.second = i + 1;
		}
	}

	// 끝 위치 endNs의 자모 편집 오타 후보를 노드로 넣는다. 오타가 없는 경로가 처음 이 위치에 닿을 때 한 번만 부른다
	// (오타가 없는 경로는 위치 순으로 진행하므로, 그때는 시작 위치에서 끝나는 노드가 들어가 있다).
	void appendFuzzyNodes(size_t endNs)
	{
		auto& r = fuzzyRange[endNs];
		for (; r.first < r.second; ++r.first)
		{
			const auto [e, b, form] = fuzzyCands[r.first];
			if (appendNewNode(out, endPosMap, (size_t)b << posMultiplierBit, (size_t)e << posMultiplierBit, form, fuzzyTypoCost))
			{
				out.back().fuzzy = true;
			}
		}
	}

	bool hasFormAlready(size_t multipliedStartPos, size_t multipliedEndPos) const
	{
		const auto scanStart = max(endPosMap[multipliedEndPos].first, (uint32_t)1), scanEnd = endPosMap[multipliedEndPos].second;
		return any_of(out.begin() + scanStart, out.begin() + scanEnd, [&](const KGraphNode& g)
		{
			const size_t startPos = g.endPos - ((g.uform.empty() ? g.form->sizeWithoutSpace() : g.uform.size()) << posMultiplierBit);
			return g.endPos == multipliedEndPos && startPos == multipliedStartPos && g.typoCost == 0 && (!g.form || g.form->hasAnyFullMorphemes);
		});
	}

	pair<bool, bool> isZFollowable(size_t pos) const
	{
		if (pos >= nsToPos.size()) return make_pair(false, false);
		const auto scanStart = endPosMap[pos << posMultiplierBit].first, scanEnd = endPosMap[pos << posMultiplierBit].second;
		bool zCodaFollowable = false, zSiotFollowable = false;
		for (auto it = out.begin() + scanStart; it != out.begin() + scanEnd; ++it)
		{
			if (it->endPos != (pos << posMultiplierBit) || !it->form) continue;
			zCodaFollowable = zCodaFollowable || it->form->zCodaAppendable;
			zSiotFollowable = zSiotFollowable || it->form->zSiotAppendable;
		}
		return make_pair(zCodaFollowable, zSiotFollowable);
	}

	void insertUnkForm(size_t startPos, size_t endPos, bool hasJClass)
	{
		if (startPos >= endPos
			|| hasFormAlready(startPos << posMultiplierBit, endPos << posMultiplierBit))
		{
			return;
		}

		size_t lastPos = out.back().endPos;
		if (lastPos < endPos)
		{
			if (lastPos && isHangulCoda(rawStr[nsToPos[lastPos]])) lastPos--; // prevent coda to be matched alone.
			if (lastPos != startPos && !hasFormAlready(lastPos << posMultiplierBit, endPos << posMultiplierBit))
			{
				auto str = rawStr.substr(nsToPos[lastPos], nsToPos[endPos - 1] + 1 - nsToPos[lastPos]);
				while (!str.empty() && isSpace(str.back())) str = str.substr(0, str.size() - 1);
				appendNewNode(out, endPosMap,
					lastPos << posMultiplierBit, endPos << posMultiplierBit,
					str);
			}
		}

		const size_t newNodeLength = endPos - startPos;
		const size_t lengthLimit = hasJClass ? maxUnkFormSizeFollowedByJClass : maxUnkFormSize;
		if (newNodeLength <= lengthLimit)
		{
			auto str = rawStr.substr(nsToPos[startPos], nsToPos[endPos - 1] + 1 - nsToPos[startPos]);
			while (!str.empty() && isSpace(str.back())) str = str.substr(0, str.size() - 1);
			appendNewNode(out, endPosMap,
				startPos << posMultiplierBit, endPos << posMultiplierBit,
				str);
		}
	}

	// 인용 뒤에 생략된 '하'(Match::quotedHaOmission)를 넣을 자리인지: 받침 없이 ㅏ·ㅑ로 끝나는 음절 + 문장부호(SF·SP·SE·SO) 0개 이상 +
	// 닫는 따옴표(' " ’ ” 」 』) 바로 뒤
	bool followsQuotedEnding(size_t pos) const
	{
		static constexpr U16StringView closingQuotes = u"'\"\u2019\u201D\u300D\u300F";
		if (pos == 0 || closingQuotes.find(rawStr[pos - 1]) == closingQuotes.npos) return false;
		size_t p = pos - 1;
		for (; p > 0; --p)
		{
			const POSTag t = identifySpecialChr(rawStr[p - 1]);
			if (t != POSTag::sf && t != POSTag::sp && t != POSTag::se && t != POSTag::so) break;
		}
		if (p == 0) return false;
		const char16_t c = rawStr[p - 1];
		if (!isHangulSyllable(c)) return false;
		const size_t vowel = (c - 0xAC00) / 28 % 21;
		return vowel == 0 || vowel == 2; // ㅏ, ㅑ
	}

	template<bool lengtheningTypoTolerant>
	void flushCandidates(size_t endPosition, ptrdiff_t startPosOffset, 
		size_t unkFormStartNsPos, size_t lastSpaceBoundaryNsPos, float typoCost,
		uint8_t startContinualTypoIdx, uint8_t endContinualTypoIdx)
	{
		auto& candidates = reinterpret_cast<Vector<FormCandidate2<lengtheningTypoTolerant>>&>(_candidates);
		for (const auto& cand : candidates)
		{
			const size_t nBegin = cand.getStartPos(endPosition) + startPosOffset;
			const size_t nEnd = cand.getEndPos(endPosition);
			const size_t lengthWithSpaces = countChrWithNormalizedSpace(nsToPos.begin() + nBegin, nsToPos.begin() + nEnd);
			const size_t formSizeWithTypos = cand.getFormSizeWithTypos(typoPtrs);

			// insert unknown form 
			if (startContinualTypoIdx == 0
				&& !isHangulCoda(cand.form->form[0]))
			{
				const bool isSTag = cand.form->form.size() == 1 &&
					isPunctClass(identifySpecialChr(cand.form->form[0]));
				if (lastSpaceBoundaryNsPos < nBegin)
				{
					insertUnkForm(lastSpaceBoundaryNsPos, nBegin, cand.form->hasJClass || isSTag);
				}
				insertUnkForm(unkFormStartNsPos, nBegin, cand.form->hasJClass || isSTag);
			}

			size_t spaceErrors = 0;
			if ((spaceErrors = countSpaceErrors(cand.form->form, &nsToPos[nBegin], &nsToPos[nEnd])) <= spaceTolerance)
			{
				//if (!cand.form->numSpaces && lengthWithSpaces > formSizeWithTypos) spaceErrors = lengthWithSpaces - formSizeWithTypos; // 오타교정과 섞여있을 경우 spaceErrors 계산 고도화 필요.
				const size_t nBeginWithCT = startContinualTypoIdx ? (nBegin << posMultiplierBit) + startContinualTypoIdx : nBegin << posMultiplierBit;
				const size_t nEndWithCT = endContinualTypoIdx ? ((nEnd - 1) << posMultiplierBit) + endContinualTypoIdx : nEnd << posMultiplierBit;
				const float cost = typoCost + cand.getTypoCost(lengtheningTypoCost);
				if (appendNewNode(out, endPosMap, nBeginWithCT, nEndWithCT, cand.form, cost))
				{
					out.back().spaceErrors = spaceErrors;
					if (cand.form->hasQuotedHaForm && !!(matchOptions & Match::quotedHaOmission) && followsQuotedEnding(nsToPos[nBegin]))
					{
						appendNewNode(out, endPosMap, nBeginWithCT, nEndWithCT, cand.form + 1, cost);
						out.back().spaceErrors = spaceErrors;
					}
				}
			}
		}
		candidates.clear();
	}

	template<ArchType arch, bool lengtheningTypoTolerant>
	void progressNode(
		const utils::FrozenTrie<kchar_t, const Form*>& trie,
		const TypoGraphNode& prevTypoNode,
		const TypoGraphNode& typoNode,
		const SearchState<lengtheningTypoTolerant>& state,
		Vector<SearchState<lengtheningTypoTolerant>>& curStates,
		size_t startOffset
	)
	{
		const Form* const fallbackFormBegin = trie.value((size_t)POSTag::nng);
		const Form* const fallbackFormEnd = trie.value((size_t)POSTag::max);

		float typoCost = state.accumulatedCost + typoNode.typoCost;
		if (typoCost > typoThreshold)
		{
			return;
		}
		auto& candidates = reinterpret_cast<Vector<FormCandidate2<lengtheningTypoTolerant>>&>(_candidates);
		char32_t prevChr = state.lastChr;
		POSTag lastChrType = prevChr ? identifySpecialChr(prevChr) : POSTag::unknown;
		ScriptType lastScriptType = prevChr ? chr2ScriptType(prevChr) : ScriptType::unknown;
		size_t specialStartNsPos = state.specialStartNsPos;
		size_t unkFormStartNsPos = state.unkFormStartNsPos;
		size_t lastSpaceBoundaryNsPos = state.lastSpaceBoundaryNsPos;

		size_t minFormLen = state.minFormLen;
		int32_t startPosOffset = state.startPosOffset;
		if (typoNode.typoCost > 0)
		{
			startPosOffset += (ptrdiff_t)typoNode.form.size() - (ptrdiff_t)(typoNode.endPos - prevTypoNode.endPos);
		}

		auto lengtheningTypoNodes = state.getLengtheningTypoNodes();
		// 장음화 오타 비용(lengtheningTypoCost * (3 + lengtheningSize))은 lengtheningSize에 대해 단조 증가하므로,
		// 남은 오타 비용 예산으로부터 더 이상 장음화를 탐색할 필요가 없는 지점을 미리 정할 수 있다.
		static constexpr size_t lengtheningSizeLimit = 8;
		size_t maxLengtheningSize = 0;
		if constexpr (lengtheningTypoTolerant)
		{
			if (lengtheningTypoCost > 0)
			{
				// TODO: 하드코딩된 장음화 오타 비용 계산식을 다른 곳과 연계하여 계산하도록 수정 필요
				const float budget = (typoThreshold - typoCost) / lengtheningTypoCost - 3;
				maxLengtheningSize = budget < 1 ? 0 : min(lengtheningSizeLimit, (size_t)budget);
			}
			else
			{
				maxLengtheningSize = lengtheningSizeLimit;
			}
		}
		// 패턴 커서는 Splitter 멤버로 공유하면 안 된다. 오타 교정이 켜진 경우 같은 위치를 여러 분기가
		// 각각 훑는데, 먼저 도달한 분기가 커서를 소비해버리면 이후 분기가 잘못된 패턴을 보게 된다.
		// 호출 단위로 유지하면 currentPos가 j에 대해 단조 증가하므로, 진입 시 한 번만 이분 탐색하고
		// 이후에는 증분 전진으로 문자당 O(1)에 처리할 수 있다.
		const size_t basePos = typoNode.endPos - typoNode.form.size();
		auto matchedPattern = matchedPatterns.cend();
		if (typoCost == 0)
		{
			matchedPattern = upper_bound(matchedPatterns.cbegin(), matchedPatterns.cend(), basePos,
				[](size_t pos, const auto& pattern) { return pos < get<0>(pattern); });
		}

		auto* curNode = state.node;
		for (size_t j = 0; j < typoNode.form.size(); ++j)
		{
			const char16_t c = typoNode.form[j];
			char32_t c32 = c;
			if (isHighSurrogate(c32) && j + 1 < typoNode.form.size())
			{
				c32 = mergeSurrogate(c32, typoNode.form[j + 1]);
			}

			bool isInPattern = false;
			if (typoCost == 0)
			{
				const size_t currentPos = basePos + j;
				// 이미 지나친 패턴을 건너뛴다.
				while (matchedPattern != matchedPatterns.cend() && get<0>(*matchedPattern) <= currentPos)
				{
					++matchedPattern;
				}
				isInPattern = matchedPattern != matchedPatterns.cend() &&
					currentPos >= get<0>(*matchedPattern) - get<1>(*matchedPattern);

				POSTag chrType = identifySpecialChr(c32);
				ScriptType scriptType = chr2ScriptType(c32);
				if (lastChrType == POSTag::sw &&
					(c32 == 0x200d || // zero width joiner
						(0x1f3fb <= c32 && c32 <= 0x1f3ff) || // skin color modifier
						scriptType == ScriptType::variation_selectors)) // variation selectors
				{
					chrType = lastChrType;
					scriptType = lastScriptType;
				}

				if (isDiscontinuous(lastChrType, isInPattern ? POSTag::unknown : chrType, lastScriptType, scriptType)
					|| lastChrType == POSTag::sso || lastChrType == POSTag::ssc)
				{
					if (lastChrType != POSTag::max && lastChrType != POSTag::unknown)
					{
						if (lastChrType != POSTag::ss) // ss 태그는 morpheme 내에 등록된 후보에서 직접 탐색하도록 한다
						{
							if (lastSpaceBoundaryNsPos < unkFormStartNsPos)
							{
								insertUnkForm(
									lastSpaceBoundaryNsPos, 
									specialStartNsPos, 
									isPunctClass(lastChrType));
							}
							insertUnkForm(
								unkFormStartNsPos,
								specialStartNsPos,
								isPunctClass(lastChrType));
							auto str = rawStr.substr(nsToPos[specialStartNsPos], (typoNode.endPos + j - typoNode.form.size()) - nsToPos[specialStartNsPos]);
							while (!str.empty() && isSpace(str.back())) str = str.substr(0, str.size() - 1);
							if (appendNewNode(out, endPosMap,
								specialStartNsPos << posMultiplierBit,
								(posToNs[typoNode.endPos + j - typoNode.form.size()]) << posMultiplierBit,
								str))
							{
								out.back().form = trie.value((size_t)lastChrType);
							}
						}
					}
					unkFormStartNsPos = specialStartNsPos;
					specialStartNsPos = posToNs[typoNode.endPos + j - typoNode.form.size()];
					if (isPunctClass(lastChrType))
					{
						lastSpaceBoundaryNsPos = specialStartNsPos;
					}
				}
				else if (chrType == POSTag::max)
				{
					unkFormStartNsPos = specialStartNsPos;
				}

				lastChrType = isInPattern ? POSTag::unknown : chrType;
				lastScriptType = scriptType;

				if (c32 >= 0x10000)
				{
				}
				else
				{
					// 공백 및 경계로 취급하는 문자
					if (chrType == POSTag::unknown && !isInPattern)
					{
						if (lastSpaceBoundaryNsPos < unkFormStartNsPos)
						{
							insertUnkForm(
								lastSpaceBoundaryNsPos,
								posToNs[typoNode.endPos + j + 1 - typoNode.form.size()],
								true);
						}
						insertUnkForm(
							unkFormStartNsPos,
							posToNs[typoNode.endPos + j + 1 - typoNode.form.size()],
							true);
						lastSpaceBoundaryNsPos = specialStartNsPos = unkFormStartNsPos = posToNs[typoNode.endPos + j + 1 - typoNode.form.size()];
						prevChr = c32;
						continue;
					}

					const size_t pos = typoNode.endPos + j - typoNode.form.size();
					const auto [zCodaFollowable, zSiotFollowable] = isZFollowable(posToNs[pos]);
					if (!!(matchOptions & Match::zCoda) && zCodaFollowable && isHangulCoda(c) && (pos + 1 >= rawStr.size() || !isHangulSyllable(rawStr[pos + 1])))
					{
						candidates.emplace_back(formBase + defaultTagSize + (c - 0x11A8) - 1);
					}
					else if (!!(matchOptions & (Match::splitSaisiot | Match::mergeSaisiot)) && zSiotFollowable && c == 0x11BA && pos + 1 < rawStr.size() && isHangulSyllable(rawStr[pos + 1]))
					{
						candidates.emplace_back(formBase + defaultTagSize + (0x11BA - 0x11A8) - 1);
					}
				}
			}
			else
			{
				if (isSpace(c32))
				{
					lastSpaceBoundaryNsPos = specialStartNsPos = unkFormStartNsPos = posToNs[typoNode.endPos + j + 1 - typoNode.form.size()];
					prevChr = c32;
					continue;
				}
			}

			if (typoNode.typoCost == 0 && matchedPattern != matchedPatterns.cend())
			{
				const auto currentEnd = typoNode.endPos + j + (c32 >= 0x10000 ? 2 : 1) - typoNode.form.size();
				while (matchedPattern != matchedPatterns.cend() && get<0>(*matchedPattern) == currentEnd)
				{
					const auto [matchedEnd, matchedLength, matchedType] = *matchedPattern;
					const auto matchedStart = matchedEnd - matchedLength;
					if (lastSpaceBoundaryNsPos < unkFormStartNsPos)
					{
						insertUnkForm(
							lastSpaceBoundaryNsPos,
							posToNs[matchedStart],
							POSTag::w_url <= matchedType && matchedType <= POSTag::w_emoji);
					}
					insertUnkForm(
						unkFormStartNsPos,
						posToNs[matchedStart],
						POSTag::w_url <= matchedType && matchedType <= POSTag::w_emoji);
					if (appendNewNode(out, endPosMap,
						posToNs[matchedStart] << posMultiplierBit,
						(posToNs[matchedEnd]) << posMultiplierBit,
						rawStr.substr(matchedStart, matchedEnd - matchedStart)
					))
					{
						out.back().form = trie.value((size_t)matchedType);
					}
					lastSpaceBoundaryNsPos = specialStartNsPos = unkFormStartNsPos = posToNs[matchedEnd];
					++matchedPattern;
				}
			}
			if (typoNode.typoCost == 0 && nextPretokenizedPattern != lastPretokenizedPattern
				&& nextPretokenizedPattern->begin - startOffset == typoNode.endPos + j - typoNode.form.size())
			{
				if (lastSpaceBoundaryNsPos < unkFormStartNsPos)
				{
					insertUnkForm(
						lastSpaceBoundaryNsPos,
						posToNs[nextPretokenizedPattern->begin - startOffset],
						false);
				}
				insertUnkForm(
					unkFormStartNsPos,
					posToNs[nextPretokenizedPattern->begin - startOffset],
					false);
				if (appendNewNode(out, endPosMap,
					posToNs[nextPretokenizedPattern->begin - startOffset] << posMultiplierBit,
					(posToNs[nextPretokenizedPattern->end - startOffset]) << posMultiplierBit,
					nextPretokenizedPattern->form
				))
				{
					if (within(nextPretokenizedPattern->form, fallbackFormBegin, fallbackFormEnd))
					{
						out.back().uform = rawStr.substr(nextPretokenizedPattern->begin - startOffset, nextPretokenizedPattern->end - nextPretokenizedPattern->begin);
					}
				}
				
				j += (nextPretokenizedPattern->end - nextPretokenizedPattern->begin) - 1;
				++nextPretokenizedPattern;
				lastChrType = POSTag::unknown;
				curNode = trie.root();
				if constexpr (lengtheningTypoTolerant)
				{
					lengtheningTypoNodes.clear();
				}
				specialStartNsPos = unkFormStartNsPos = lastSpaceBoundaryNsPos = posToNs[typoNode.endPos + j + 1 - typoNode.form.size()];
				continue;
			}
			const size_t codeUnitSize = c32 >= 0x10000 ? 2 : 1;
			if constexpr (lengtheningTypoTolerant)
			{
				static uint8_t lengtheningVowelTable[] = {
					0, // ㅏ
					1, // ㅐ
					0, // ㅑ
					1, // ㅒ
					4, // ㅓ
					5, // ㅔ
					4, // ㅕ
					5, // ㅖ
					8, // ㅗ
					0, // ㅘ
					1, // ㅙ
					1, // ㅚ
					8, // ㅛ
					13, // ㅜ
					4, // ㅝ
					5, // ㅞ
					20, // ㅟ
					13, // ㅠ
					18, // ㅡ
					20, // ㅢ
					20, // ㅣ
				};

				const size_t prevLengtheningSize = lengtheningTypoNodes.size();
				if (maxLengtheningSize && prevChr && isHangulSyllable(prevChr) &&
					(u'아' <= c && c < u'자') && lengtheningVowelTable[extractVowel(prevChr)] == extractVowel(c))
				{
					lengtheningTypoNodes.emplace_back(1, curNode);
					for (size_t i = 0; i < prevLengtheningSize; ++i)
					{
						auto& node = lengtheningTypoNodes[i];
						if (node.first < maxLengtheningSize)
						{
							lengtheningTypoNodes.emplace_back(node.first + 1, node.second);
						}
					}
				}

				size_t outputIdx = 0;
				for (size_t i = 0; i < prevLengtheningSize; ++i)
				{
					auto& node = lengtheningTypoNodes[i];
					for (size_t k = 0; k < codeUnitSize && node.second; ++k)
					{
						node.second = node.second->template nextOpt<arch>(trie, typoNode.form[j + k]);
					}
					if (!node.second) continue;
					if (find(lengtheningTypoNodes.begin(), lengtheningTypoNodes.begin() + outputIdx, node) != lengtheningTypoNodes.begin() + outputIdx) continue;
					lengtheningTypoNodes[outputIdx++] = node;
				}
				for (size_t i = prevLengtheningSize; i < lengtheningTypoNodes.size(); ++i)
				{
					auto& node = lengtheningTypoNodes[i];
					if (find(lengtheningTypoNodes.begin(), lengtheningTypoNodes.begin() + outputIdx, node) != lengtheningTypoNodes.begin() + outputIdx) continue;
					lengtheningTypoNodes[outputIdx++] = node;
				}
				lengtheningTypoNodes.erase(lengtheningTypoNodes.begin() + outputIdx, lengtheningTypoNodes.end());
			}
			prevChr = isInPattern ? 0 : c32;

			for (size_t k = 0; k < codeUnitSize; ++k)
			{
				if (minFormLen > 0 || typoNode.typoCost > 0) ++minFormLen;
				const char16_t trieChr = typoNode.form[j + k];
				auto* nextNode = curNode->template nextOpt<arch>(trie, trieChr);
				while (!nextNode)
				{
					curNode = curNode->fail();
					if (!curNode) break;
					nextNode = curNode->template nextOpt<arch>(trie, trieChr);
				}
				if (nextNode)
				{
					curNode = nextNode;
				}
				else
				{
					if (typoCost > 0) return;
					curNode = trie.root();
				}

				const bool isLastCodeUnit = k + 1 == codeUnitSize;
				// 오타가 있는 경우 전체 형태가 포함된 후보만 탐색.
				if (isLastCodeUnit && (typoNode.typoCost == 0 || j + codeUnitSize == typoNode.form.size()))
				{
					if (nextNode && !(typoCost > 0 && curNode->depth < minFormLen)) // typoCost > 0인 경우 early pruning
					{
						for (auto submatcher = curNode; submatcher; submatcher = submatcher->fail())
						{
							const Form* cand = submatcher->val(trie);
							if (!cand) break;
							else if (!trie.hasSubmatch(cand))
							{
								if (cand->form.size() < minFormLen) break;
								forEachFormIgnoringSpace(cand, [&](const Form* f) { candidates.emplace_back(f); });
							}
						}
					}

					// 장음화 노드는 메인 탐색과 독립적인 경로이므로 메인 탐색과 무관하게 후보를 수집함.
					if constexpr (lengtheningTypoTolerant)
					{
						for (auto [lengtheningSize, node] : lengtheningTypoNodes)
						{
							const Form* cand = node->val(trie);
							if (cand && !trie.hasSubmatch(cand))
							{
								if (cand->form.size() < minFormLen) continue;
								forEachFormIgnoringSpace(cand, [&](const Form* f) { candidates.emplace_back(f, lengtheningSize); });
							}
						}
					}
				}
			}
			j += codeUnitSize - 1;

			const size_t endPos = typoNode.endPos + j + 1 - typoNode.form.size();
			flushCandidates<lengtheningTypoTolerant>(posToNs[endPos], 
				startPosOffset, unkFormStartNsPos, lastSpaceBoundaryNsPos, 
				typoCost, state.startContinualTypoIdx, typoNode.continualTypoIdx);
			if (typoCost == 0 && !fuzzyRange.empty()) appendFuzzyNodes(posToNs[endPos]);
		}
		if (typoCost == 0 && lastChrType != POSTag::max && lastChrType != POSTag::unknown)
		{
			if (lastChrType != POSTag::ss) // ss 태그는 morpheme 내에 등록된 후보에서 직접 탐색하도록 한다
			{
				if (lastSpaceBoundaryNsPos < unkFormStartNsPos)
				{
					insertUnkForm(
						lastSpaceBoundaryNsPos,
						specialStartNsPos,
						isPunctClass(lastChrType));
				}
				insertUnkForm(
					unkFormStartNsPos,
					specialStartNsPos,
					isPunctClass(lastChrType));
				auto str = rawStr.substr(nsToPos[specialStartNsPos], typoNode.endPos - nsToPos[specialStartNsPos]);
				while (!str.empty() && isSpace(str.back())) str = str.substr(0, str.size() - 1);
				if (appendNewNode(out, endPosMap,
					specialStartNsPos << posMultiplierBit,
					(posToNs[typoNode.endPos]) << posMultiplierBit,
					str))
				{
					out.back().form = trie.value((size_t)lastChrType);
				}
				unkFormStartNsPos = specialStartNsPos;
				if (isPunctClass(lastChrType))
				{
					lastSpaceBoundaryNsPos = posToNs[typoNode.endPos];
				}
			}
		}

		if (curNode)
		{
			if (typoNode.continualTypoIdx)
			{
				curNode = trie.root();
				typoCost = 0;
				minFormLen = 0;
				startPosOffset = -1;
				if (!curStates.empty()) return;
				if constexpr (lengtheningTypoTolerant) lengtheningTypoNodes.clear();
			}

			size_t numLengtheningTypoNodes = 0;
			if constexpr (lengtheningTypoTolerant) numLengtheningTypoNodes = lengtheningTypoNodes.size();

			if (typoCost > 0 && curNode->depth < minFormLen && numLengtheningTypoNodes == 0)
			{
				// early pruning
			}
			else
			{
				curStates.emplace_back(curNode, typoCost, minFormLen, startPosOffset, 
					specialStartNsPos, unkFormStartNsPos, lastSpaceBoundaryNsPos,
					prevChr, typoNode.continualTypoIdx ? typoNode.continualTypoIdx : state.startContinualTypoIdx);
				if constexpr (lengtheningTypoTolerant)
				{
					curStates.back().lengtheningTypoNodes = std::move(lengtheningTypoNodes);
				}
			}
		}
	}

	template<ArchType arch, bool lengtheningTypoTolerant>
	void search(const utils::FrozenTrie<kchar_t, const Form*>& trie, size_t startOffset)
	{
		const size_t totEndPos = nsToPos.back() + 1;
		auto& searchStates = reinterpret_cast<Vector<Vector<SearchState<lengtheningTypoTolerant>>>&>(_searchStates);
		searchStates.resize(typoGraph.size());
		searchStates[0].emplace_back(trie.root());
		for (size_t i = 1; i < typoGraph.size(); ++i)
		{
			const auto& typoNode = typoGraph[i];
			auto& curStates = searchStates[i];
			for (auto* prev = typoNode.getPrev(); prev; prev = prev->getSibling())
			{
				const auto& prevStates = searchStates[prev - typoGraph.data()];
				for (auto& state : prevStates)
				{
					progressNode<arch, lengtheningTypoTolerant>(trie, *prev, typoNode, state, curStates, startOffset);
				}
			}

			if (typoNode.typoCost == 0 && typoNode.endPos == totEndPos)
			{
				// this is end of input node with no typo
				for (auto& state : curStates)
				{
					if (state.lastSpaceBoundaryNsPos < state.unkFormStartNsPos)
					{
						insertUnkForm(state.lastSpaceBoundaryNsPos,
							posToNs[totEndPos], true);
					}
					insertUnkForm(state.unkFormStartNsPos, 
						posToNs[totEndPos], true);
				}
			}
		}
		appendNewNode(out, endPosMap, (nsToPos.size() << posMultiplierBit), (nsToPos.size() << posMultiplierBit) + 1, nullptr);
		out.back().endPos = nsToPos.size() << posMultiplierBit;
		searchStates.clear();
	}

	void writeResult(Vector<KGraphNode>& ret, size_t startOffset, size_t stopOffset)
	{
		removeUnconnected(ret, out, endPosMap);
		for (size_t i = 1; i < ret.size() - 1; ++i)
		{
			auto& r = ret[i];
			r.startPos = nsToPos[r.startPos >> posMultiplierBit] + startOffset;
			r.endPos = nsToPos[((r.endPos + (1 << posMultiplierBit) - 1) >> posMultiplierBit) - 1] + 1 + startOffset;
		}
		ret.back().startPos = ret.back().endPos = startOffset + stopOffset;
	}
};

template<ArchType arch>
size_t splitByTrieUsingTypo(
	Vector<KGraphNode>& ret,
	const Form* formBase,
	const size_t* typoPtrs,
	const utils::FrozenTrie<kchar_t, const Form*>& trie,
	U16StringView str,
	size_t startOffset,
	Match matchOptions,
	Dialect allowedDialect,
	size_t maxUnkFormSize,
	size_t maxUnkFormSizeFollowedByJClass,
	size_t spaceTolerance,
	const PreparedTypoTransformer* typoTransformer,
	float typoThreshold,
	const PretokenizedSpanGroup::Span*& pretokenizedFirst,
	const PretokenizedSpanGroup::Span* pretokenizedLast
)
{
	Splitter splitter;
	splitter.init(
		formBase,
		typoPtrs,
		matchOptions,
		allowedDialect,
		maxUnkFormSize,
		maxUnkFormSizeFollowedByJClass,
		spaceTolerance,
		typoThreshold
	);

	size_t stopPos = splitter.preparePattern(
		str, 
		startOffset, 
		pretokenizedFirst,
		pretokenizedLast);
	if (splitter.nsToPos.empty())
	{
		ret.emplace_back();
		ret.emplace_back(0, 0, nullptr);
		while (stopPos < str.size() && isSpace(str[stopPos])) ++stopPos;
		return stopPos + startOffset;
	}
	splitter.buildTypoGraph(str.substr(0, stopPos), typoTransformer);
	if (isfinite(splitter.fuzzyTypoCost)) splitter.findFuzzyForms<arch>(trie);
	if (isfinite(splitter.lengtheningTypoCost))
	{
		splitter.search<arch, true>(trie, startOffset);
	}
	else
	{
		splitter.search<arch, false>(trie, startOffset);
	}
	splitter.writeResult(ret, startOffset, stopPos);
	return stopPos + startOffset;
}

template<ArchType arch,
	bool typoTolerant,
	bool continualTypoTolerant,
	bool lengtheningTypoTolerant
>
size_t kiwi::splitByTrie(
	Vector<KGraphNode>& ret,
	const Form* formBase,
	const size_t* typoPtrs,
	const utils::FrozenTrie<kchar_t, const Form*>& trie,
	U16StringView str,
	size_t startOffset,
	Match matchOptions,
	Dialect allowedDialect,
	size_t maxUnkFormSize,
	size_t maxUnkFormSizeFollowedByJClass,
	size_t spaceTolerance,
	const PreparedTypoTransformer* typoTransformer,
	float typoThreshold,
	float continualTypoCost,
	float lengtheningTypoCost,
	const PretokenizedSpanGroup::Span*& pretokenizedFirst,
	const PretokenizedSpanGroup::Span* pretokenizedLast
)
{
	// 오타를 넣어 빌드한 사전(TypoForm)은 예전 splitter만 다룰 수 있다
	if (!typoTolerant && !(matchOptions & Match::useOldSplitter)) return splitByTrieUsingTypo<arch>(ret, formBase, typoPtrs, trie, str, startOffset, matchOptions, allowedDialect, maxUnkFormSize, maxUnkFormSizeFollowedByJClass, spaceTolerance, typoTransformer, typoThreshold, pretokenizedFirst, pretokenizedLast);
	/*
	* posMultiplier는 연철 교정 모드(continualTypoTolerant)에서 사용된다.
	* 이 경우 음절 경계로 분할되는 형태소들은 모두 4의 배수로 인덱싱되고
	* 연철되어 두 음절에 걸쳐 있는 형태소들은 4n + 1, 2, 3으로 인덱싱된다.
	* 4n + 1: 받침 + 초성 ㅇ이 연철되어 결합한 경우(ex: 사람이 -> 사라미)
	* 4n + 2: 받침 + 초성 ㅎ이 연철되어 결합한 경우(ex: 급하다 -> 그파다)
	* 4n + 3: ㅎ 받침 + ㅎ이 아닌 초성이 연철되어 결합한 경우(ex: 않다 -> 안타)
	*
	* 연철 교정 모드가 사용되지 않을 경우
	* '사라ㅁ이'에서 형태소 '사라ㅁ'과 '이'의 (시작, 끝지점)은 각각 (0, 3), (3, 4)가 된다.
	* 연철 교정 모드가 사용될 경우
	* '사라ㅁ이'에서 형태소 '사라ㅁ'과 '이'의 (시작, 끝지점)은 각각 (0, 12), (12, 16)가 된다.
	* 그리고 '사라미'에서는 형태소 '사라ㅁ'은 (0, 9), '이'는 (9, 12)가 된다.
	*/
	static constexpr size_t posMultiplier = continualTypoTolerant ? 4 : 1;

	/*
	* endPosMap[i]에는 out[x].endPos == i를 만족하는 첫번째 x(first)와 마지막 x + 1(second)가 들어 있다.
	* first == second인 경우 endPos가 i인 노드가 없다는 것을 의미한다.
	* first <= x && x < second인 out[x] 중에는 endPos가 i가 아닌 것도 있을 수 있으므로 주의해야 한다.
	*/
	thread_local Vector<pair<uint32_t, uint32_t>> endPosMap;
	endPosMap.clear();
	endPosMap.resize(str.size() * posMultiplier + 1, make_pair<uint32_t, uint32_t>(-1, -1));
	endPosMap[0] = make_pair(0, 1);
	
	thread_local Vector<uint32_t> nonSpaces;
	nonSpaces.clear();
	nonSpaces.reserve(str.size() * posMultiplier);

	thread_local Vector<KGraphNode> out;
	out.clear();
	out.emplace_back();
	size_t n = 0;
	Vector<FormCandidate<typoTolerant, continualTypoTolerant, lengtheningTypoTolerant>> candidates;
	using NodePtrTy = decltype(trie.root());
	auto* curNode = trie.root();
	auto* curNodeForTypo = trie.root();
	auto* nextNode = trie.root();
	Vector<pair<size_t, NodePtrTy>> continualTypoRightNodes;
	Vector<pair<size_t, NodePtrTy>> lengtheningTypoNodes;

	size_t lastSpecialEndPos = 0, specialStartPos = 0;
	POSTag chrType, lastChrType = POSTag::unknown, lastMatchedPattern = POSTag::unknown;
	ScriptType scriptType, lastScriptType = ScriptType::unknown;
	auto flushBranch = [&](size_t unkFormEndPos = 0, size_t unkFormEndPosWithSpace = 0, bool specialMatched = false)
	{
		if (!candidates.empty())
		{
			bool alreadySpecialChrProcessed = false;
			for (auto& cand : candidates)
			{
				const size_t nBegin = cand.getStartPos(nonSpaces.size() * posMultiplier) / posMultiplier,
					nBeginWithMultiplier = cand.getStartPos(nonSpaces.size() * posMultiplier),
					nEndWithMultiplier = cand.getEndPos(nonSpaces.size() * posMultiplier);
				const auto scanStart = max(endPosMap[nBeginWithMultiplier].first, (uint32_t)1), scanEnd = endPosMap[nBeginWithMultiplier].second;
				const bool longestMatched = scanStart < scanEnd && any_of(out.begin() + scanStart, out.begin() + scanEnd, [&](const KGraphNode& g)
				{
					const size_t startPos = g.endPos - (g.uform.empty() ? g.form->sizeWithoutSpace() : g.uform.size()) * posMultiplier;
					return nBeginWithMultiplier == g.endPos && (lastSpecialEndPos * posMultiplier == startPos || specialStartPos * posMultiplier == startPos);
				});

				// insert unknown form 
				if (nBeginWithMultiplier % posMultiplier == 0
					&& nEndWithMultiplier % posMultiplier == 0
					&& nBegin > lastSpecialEndPos && !longestMatched
					&& !isHangulCoda(cand.form->form[0]))
				{
					{
						size_t lastPos = out.back().endPos;

						if (lastPos < nBegin)
						{
							if (lastPos && isHangulCoda(str[nonSpaces[lastPos]])) lastPos--; // prevent coda to be matched alone.
							if (lastPos != lastSpecialEndPos)
							{
								appendNewNode(out, endPosMap,
									lastPos * posMultiplier, nBegin * posMultiplier,
									str.substr(nonSpaces[lastPos], nonSpaces[nBegin] - nonSpaces[lastPos]));
							}
						}
					}

					const size_t newNodeLength = nBegin - lastSpecialEndPos;
					const size_t lengthLimit = cand.form->hasJClass ? maxUnkFormSizeFollowedByJClass : maxUnkFormSize;
					if (newNodeLength <= lengthLimit)
					{
						appendNewNode(out, endPosMap,
							lastSpecialEndPos * posMultiplier, nBegin * posMultiplier,
							str.substr(nonSpaces[lastSpecialEndPos], nonSpaces[nBegin] - nonSpaces[lastSpecialEndPos]));
					}
				}

				// if special character
				if (cand.form->candidate()[0] <= trie.value((size_t)POSTag::sn)->candidate()[0])
				{
					// special character should be processed one by one chr.
					if (!alreadySpecialChrProcessed)
					{
						if (appendNewNode(out, endPosMap,
							(nonSpaces.size() - 1) * posMultiplier, nEndWithMultiplier,
							U16StringView{ cand.form->form.data() + cand.form->form.size() - 1, 1 }))
						{
							out.back().form = trie.value((size_t)cand.form->candidate()[0]->tag);
						}
						lastSpecialEndPos = nonSpaces.size();
						alreadySpecialChrProcessed = true;
					}
				}
				else
				{
					const size_t lengthWithSpaces = countChrWithNormalizedSpace(nonSpaces.begin() + nBegin, nonSpaces.end());
					const size_t formSizeWithTypos = cand.getFormSizeWithTypos(typoPtrs);
					size_t spaceErrors = 0;
					if (lengthWithSpaces <= formSizeWithTypos + spaceTolerance
						&& (!cand.form->numSpaces || (spaceErrors = countSpaceErrors(cand.form->form, nonSpaces.data() + nBegin, nonSpaces.data() + nonSpaces.size())) <= spaceTolerance))
					{
						if (!cand.form->numSpaces && lengthWithSpaces > formSizeWithTypos) spaceErrors = lengthWithSpaces - formSizeWithTypos;
						const float typoCost = cand.getTypoCost();
						if (appendNewNode(out, endPosMap,
							nBeginWithMultiplier, nEndWithMultiplier,
							cand.form, typoCost))
						{
							out.back().spaceErrors = spaceErrors;
							if (typoTolerant)
							{
								out.back().typoFormId = cand.getTypoId();
							}
						}
					}
				}
			}
			candidates.clear();
		}
		else if (out.size() > 1 && !specialMatched)
		{
			const size_t lastPos = out.back().endPos;
			if (lastPos < unkFormEndPos && !isHangulCoda(str[nonSpaces[lastPos]]))
			{
				appendNewNode(out, endPosMap,
					lastPos * posMultiplier, unkFormEndPos * posMultiplier,
					str.substr(nonSpaces[lastPos], unkFormEndPosWithSpace - nonSpaces[lastPos]));
			}
		}

		const auto scanStart = max(endPosMap[unkFormEndPos * posMultiplier].first, (uint32_t)1), scanEnd = endPosMap[unkFormEndPos * posMultiplier].second;
		const bool duplicated = scanStart < scanEnd && any_of(out.begin() + scanStart, out.begin() + scanEnd, [&](const KGraphNode& g)
		{
			const size_t startPos = g.endPos - (g.uform.empty() ? g.form->sizeWithoutSpace() : g.uform.size()) * posMultiplier;
			return startPos == lastSpecialEndPos * posMultiplier && g.endPos == unkFormEndPos * posMultiplier;
		});
		if (unkFormEndPos > lastSpecialEndPos && !duplicated)
		{
			appendNewNode(out, endPosMap,
				lastSpecialEndPos * posMultiplier, unkFormEndPos * posMultiplier,
				str.substr(nonSpaces[lastSpecialEndPos], unkFormEndPosWithSpace - nonSpaces[lastSpecialEndPos]));
		}
	};

	bool zCodaFollowable = false, zSiotFollowable = false;
	const Form* const fallbackFormBegin = trie.value((size_t)POSTag::nng);
	const Form* const fallbackFormEnd = trie.value((size_t)POSTag::max);
	for (; n < str.size(); ++n)
	{
		char16_t c = str[n];
		char32_t c32 = c;
		if (isHighSurrogate(c32) && n + 1 < str.size())
		{
			c32 = mergeSurrogate(c32, str[n + 1]);
		}

		// Pretokenized 매칭
		if (pretokenizedFirst < pretokenizedLast && pretokenizedFirst->begin == n + startOffset)
		{
			if (lastChrType != POSTag::unknown)
			{
				// sequence of speical characters found
				if (lastChrType != POSTag::max && !isWebTag(lastChrType))
				{
					if (appendNewNode(out, endPosMap,
						specialStartPos * posMultiplier, nonSpaces.size() * posMultiplier,
						U16StringView{ &str[nonSpaces[specialStartPos]], n - nonSpaces[specialStartPos] }))
					{
						out.back().form = trie.value((size_t)lastChrType);
					}
				}
				lastSpecialEndPos = specialStartPos;
				specialStartPos = nonSpaces.size();
			}

			uint32_t length = pretokenizedFirst->end - pretokenizedFirst->begin;
			flushBranch(nonSpaces.size(), n);
			if (appendNewNode(out, endPosMap,
				nonSpaces.size() * posMultiplier, (nonSpaces.size() + length) * posMultiplier,
				pretokenizedFirst->form))
			{
				if (within(pretokenizedFirst->form, fallbackFormBegin, fallbackFormEnd))
				{
					out.back().uform = U16StringView{ &str[n], length };
				}
			}

			nonSpaces.resize(nonSpaces.size() + length);
			iota(nonSpaces.end() - length, nonSpaces.end(), n);
			n += length - 1;
			specialStartPos = lastSpecialEndPos = nonSpaces.size();
			pretokenizedFirst++;
			chrType = POSTag::max;
			curNode = trie.root();
			goto continueFor;
		}

		// 패턴 매칭
		{
			auto m = matchPattern(n ? str[n - 1] : u' ', str.data() + n, str.data() + str.size(), matchOptions);
			chrType = m.second;
			if (chrType != POSTag::unknown)
			{
				if (lastChrType != POSTag::unknown)
				{
					// sequence of speical characters found
					if (lastChrType != POSTag::max && !isWebTag(lastChrType))
					{
						if (appendNewNode(out, endPosMap,
							specialStartPos * posMultiplier, nonSpaces.size() * posMultiplier,
							U16StringView{ &str[nonSpaces[specialStartPos]], n - nonSpaces[specialStartPos] }))
						{
							out.back().form = trie.value((size_t)lastChrType);
						}
					}
					lastSpecialEndPos = specialStartPos;
					specialStartPos = nonSpaces.size();
				}

				size_t patStart = nonSpaces.size();
				for (size_t i = 0; i < m.first; ++i)
				{
					flushBranch(nonSpaces.size(), n + i, i > 0);
					nextNode = curNode->template nextOpt<arch>(trie, str[n + i]);
					while (!nextNode) // if curNode has no exact next node, goto fail
					{
						if (curNode->fail())
						{
							curNode = curNode->fail();
							nextNode = curNode->template nextOpt<arch>(trie, str[n + i]);
						}
						else
						{
							nonSpaces.emplace_back(n + i);
							goto continuePatternFor;
						}
					}
					nonSpaces.emplace_back(n + i);
					// from this, curNode has the exact next node
					curNode = nextNode;
					// if it has exit node, a pattern has found
					for (auto submatcher = curNode; submatcher; submatcher = submatcher->fail())
					{
						const Form* cand = submatcher->val(trie);
						if (!cand) break;
						else if (!trie.hasSubmatch(cand))
						{
							if (!insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect)) break;
						}
					}
				continuePatternFor:;
				}
				flushBranch(nonSpaces.size(), n + m.first, true);

				if (appendNewNode(out, endPosMap,
					patStart * posMultiplier, (patStart + m.first) * posMultiplier,
					U16StringView{ &str[n], m.first }))
				{
					out.back().form = trie.value((size_t)chrType);
				}

				n += m.first - 1;
				lastMatchedPattern = m.second;
				// SN태그 패턴 매칭의 경우 Web태그로 치환하여 Web와 동일하게 처리되도록 한다
				if (chrType == POSTag::sn)
				{
					chrType = POSTag::w_url;
					lastMatchedPattern = POSTag::w_url;
				}
				goto continueFor;
			}
		}

		chrType = identifySpecialChr(c32);
		scriptType = chr2ScriptType(c32);
		if (lastChrType == POSTag::sw &&
			(c32 == 0x200d || // zero width joiner
				(0x1f3fb <= c32 && c32 <= 0x1f3ff) || // skin color modifier
				scriptType == ScriptType::variation_selectors)) // variation selectors
		{
			chrType = lastChrType;
			scriptType = lastScriptType;
		}

		if (isDiscontinuous(lastChrType, chrType, lastScriptType, scriptType) || lastChrType == POSTag::sso || lastChrType == POSTag::ssc)
		{
			// sequence of speical characters found
			if (lastChrType != POSTag::max && lastChrType != POSTag::unknown && lastChrType != lastMatchedPattern)
			{
				const auto scanStart = max(endPosMap[specialStartPos * posMultiplier].first, (uint32_t)1), scanEnd = endPosMap[specialStartPos * posMultiplier].second;
				const bool duplicated = scanStart < scanEnd && any_of(out.begin() + scanStart, out.begin() + scanEnd, [&](const KGraphNode& g)
				{
					return specialStartPos * posMultiplier == g.endPos;
				});
				if (nonSpaces.size() > lastSpecialEndPos && specialStartPos > lastSpecialEndPos && !duplicated)
				{
					appendNewNode(out, endPosMap,
						lastSpecialEndPos * posMultiplier, specialStartPos * posMultiplier,
						str.substr(nonSpaces[lastSpecialEndPos], nonSpaces[specialStartPos] - nonSpaces[lastSpecialEndPos]));
				}

				if (lastChrType != POSTag::ss) // ss 태그는 morpheme 내에 등록된 후보에서 직접 탐색하도록 한다
				{
					if (appendNewNode(out, endPosMap,
						specialStartPos * posMultiplier, nonSpaces.size() * posMultiplier,
						U16StringView{ &str[nonSpaces[specialStartPos]], n - nonSpaces[specialStartPos] }))
					{
						out.back().form = trie.value((size_t)lastChrType);
					}
				}
			}
			lastSpecialEndPos = (lastChrType == POSTag::sso || lastChrType == POSTag::ssc) ? nonSpaces.size() : specialStartPos;
			specialStartPos = nonSpaces.size();
		}
		lastMatchedPattern = POSTag::unknown;

		// 문장 종결 지점이 나타나거나 Graph가 너무 길어지면 공백 문자에서 중단
		if (chrType == POSTag::unknown && ((lastChrType == POSTag::sf && n >= 4) || n > 4096))
		{
			if (!isSpace(str[n - 3]) && !isSpace(str[n - 2]))
			{
				lastChrType = chrType;
				lastScriptType = scriptType;
				break;
			}
		}
		// 혹은 공백 문자가 아예 없는 경우 너무 길어지는 것을 방지하기 위해 강제로 중단
		else if (n >= 8192)
		{
			lastChrType = chrType;
			lastScriptType = scriptType;
			break;
		}

		// 공백문자를 무시하고 분할 진행
		if (chrType == POSTag::unknown)
		{
			flushBranch(nonSpaces.size(), n);
			lastSpecialEndPos = nonSpaces.size();
			goto continueFor;
		}

		if (isOldHangulToneMark(c))
		{
			flushBranch(nonSpaces.size(), n);
			goto continueFor;
		}

		curNodeForTypo = curNode;
		nextNode = curNode->template nextOpt<arch>(trie, c);
		while (!nextNode) // if curNode has no exact next node, goto fail
		{
			if (curNode->fail())
			{
				curNode = curNode->fail();
				nextNode = curNode->template nextOpt<arch>(trie, c);
			}
			else
			{
				if (chrType != POSTag::max)
				{
					flushBranch(specialStartPos, specialStartPos < nonSpaces.size() ? nonSpaces[specialStartPos] : n);
				}
				else
				{
					flushBranch();
				}

				// spaceTolerance == 0이고 공백 문자인 경우
				if (chrType == POSTag::unknown)
				{
					lastSpecialEndPos = nonSpaces.size();
				}
				// 그 외의 경우
				else
				{
					nonSpaces.emplace_back(n);
					if (c32 >= 0x10000) nonSpaces.emplace_back(++n);
					if (chrType != POSTag::max)
					{
						lastSpecialEndPos = nonSpaces.size();
					}
				}

				if (!!(matchOptions & Match::zCoda) && zCodaFollowable && isHangulCoda(c) && (n + 1 >= str.size() || !isHangulSyllable(str[n + 1])))
				{
					candidates.emplace_back(formBase + defaultTagSize + (c - 0x11A8) - 1, 0, (nonSpaces.size() - 1) * posMultiplier);
				}
				else if (!!(matchOptions & (Match::splitSaisiot | Match::mergeSaisiot)) && zSiotFollowable && c == 0x11BA && n + 1 < str.size() && isHangulSyllable(str[n + 1]))
				{
					candidates.emplace_back(formBase + defaultTagSize + (0x11BA - 0x11A8) - 1, 0, (nonSpaces.size() - 1) * posMultiplier);
				}
				zCodaFollowable = false;
				zSiotFollowable = false;

				// invalidate typo nodes
				if (continualTypoTolerant)
				{
					continualTypoRightNodes.clear();
				}

				if (lengtheningTypoTolerant)
				{
					lengtheningTypoNodes.clear();
				}

				goto continueFor;
			}
		}

		if (continualTypoTolerant)
		{
			size_t outputIdx = 0;
			for (auto& rn : continualTypoRightNodes)
			{
				rn.second = rn.second->template nextOpt<arch>(trie, c);
				if (!rn.second) continue;
				continualTypoRightNodes[outputIdx++] = rn;
			}
			continualTypoRightNodes.resize(outputIdx);
		}

		if (lengtheningTypoTolerant)
		{
			static uint8_t lengthenVowelTable[] = {
				0, // ㅏ
				1, // ㅐ
				0, // ㅑ
				1, // ㅒ
				4, // ㅓ
				5, // ㅔ
				4, // ㅕ
				5, // ㅖ
				8, // ㅗ
				0, // ㅘ
				1, // ㅙ
				1, // ㅚ
				8, // ㅛ
				13, // ㅜ
				4, // ㅝ
				5, // ㅞ
				20, // ㅟ
				13, // ㅠ
				18, // ㅡ
				20, // ㅢ
				20, // ㅣ
			};
			const size_t prevLengtheningSize = lengtheningTypoNodes.size();
			if (n > 0 && isHangulSyllable(str[n - 1]) &&
				(u'아' <= c && c < u'자') && lengthenVowelTable[extractVowel(str[n - 1])] == extractVowel(c))
			{
				lengtheningTypoNodes.emplace_back(1, curNodeForTypo);
				for (size_t i = 0; i < prevLengtheningSize; ++i)
				{
					auto& node = lengtheningTypoNodes[i];
					lengtheningTypoNodes.emplace_back(node.first + 1, node.second);
				}
			}

			thread_local UnorderedSet<pair<size_t, NodePtrTy>> uniq;
			uniq.clear();
			size_t outputIdx = 0;
			for (size_t i = 0; i < prevLengtheningSize; ++i)
			{
				auto& node = lengtheningTypoNodes[i];
				node.second = node.second->template nextOpt<arch>(trie, c);
				if (!node.second) continue;
				if (!uniq.emplace(node).second) continue;
				lengtheningTypoNodes[outputIdx++] = node;
			}
			for (size_t i = prevLengtheningSize; i < lengtheningTypoNodes.size(); ++i)
			{
				auto& node = lengtheningTypoNodes[i];
				if (!uniq.emplace(node).second) continue;
				lengtheningTypoNodes[outputIdx++] = node;
			}
			lengtheningTypoNodes.erase(lengtheningTypoNodes.begin() + outputIdx, lengtheningTypoNodes.end());
		}

		if (chrType != POSTag::max)
		{
			flushBranch(specialStartPos, specialStartPos < nonSpaces.size() ? nonSpaces[specialStartPos] : n);
		}
		else
		{
			flushBranch();
		}

		nonSpaces.emplace_back(n);

		if (!!(matchOptions & Match::zCoda) && zCodaFollowable && isHangulCoda(c) && (n + 1 >= str.size() || !isHangulSyllable(str[n + 1])))
		{
			candidates.emplace_back(formBase + defaultTagSize + (c - 0x11A8) - 1, 0, (nonSpaces.size() - 1) * posMultiplier);
		}
		else if (!!(matchOptions & (Match::splitSaisiot | Match::mergeSaisiot)) && zSiotFollowable && c == 0x11BA && n + 1 < str.size() && isHangulSyllable(str[n + 1]))
		{
			candidates.emplace_back(formBase + defaultTagSize + (0x11BA - 0x11A8) - 1, 0, (nonSpaces.size() - 1) * posMultiplier);
		}
		zCodaFollowable = false;
		zSiotFollowable = false;

		if (continualTypoTolerant && lastChrType == POSTag::max)
		{
			insertContinualTypoNode<arch>(candidates, continualTypoRightNodes, ContinualIeungDecomposer{},
				continualTypoCost, c, formBase, typoPtrs, trie, str, nonSpaces, curNodeForTypo, allowedDialect);
			insertContinualTypoNode<arch>(candidates, continualTypoRightNodes, ContinualHieutDecomposer{},
				continualTypoCost, c, formBase, typoPtrs, trie, str, nonSpaces, curNodeForTypo, allowedDialect);
			insertContinualTypoNode<arch>(candidates, continualTypoRightNodes, ContinualCodaDecomposer{},
				continualTypoCost, c, formBase, typoPtrs, trie, str, nonSpaces, curNodeForTypo, allowedDialect);
		}

		// from this, curNode has the exact next node
		curNode = nextNode;
		// if it has exit node, patterns have been found
		for (auto submatcher = curNode; submatcher; submatcher = submatcher->fail())
		{
			const Form* cand = submatcher->val(trie);
			if (!cand) break;
			else if (!trie.hasSubmatch(cand))
			{
				zCodaFollowable = zCodaFollowable || getForm<typoTolerant>(cand, formBase).zCodaAppendable;
				zSiotFollowable = zSiotFollowable || getForm<typoTolerant>(cand, formBase).zSiotAppendable;
				if (!insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect)) break;
			}
		}

		if (continualTypoTolerant)
		{
			for (auto& rn : continualTypoRightNodes)
			{
				const Form* cand = rn.second->val(trie);
				if (cand && !trie.hasSubmatch(cand))
				{
					if (!insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect, rn.first, 0, continualTypoCost / 2)) break;
				}
			}
		}

		if (lengtheningTypoTolerant)
		{
			for (auto& node : lengtheningTypoNodes)
			{
				const Form* cand = node.second->val(trie);
				if (cand && !trie.hasSubmatch(cand))
				{
					insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect, 0, 0, lengtheningTypoCost * (3 + node.first), node.first);
				}
			}
		}

	continueFor:
		lastChrType = chrType;
		lastScriptType = scriptType;
	}

	// sequence of speical characters found
	if (lastChrType != POSTag::max && lastChrType != POSTag::unknown && !isWebTag(lastChrType))
	{
		const auto scanStart = max(endPosMap[specialStartPos * posMultiplier].first, (uint32_t)1), scanEnd = endPosMap[specialStartPos * posMultiplier].second;
		const bool duplicated = scanStart < scanEnd && any_of(out.begin() + scanStart, out.begin() + scanEnd, [&](const KGraphNode& g)
		{
			return specialStartPos * posMultiplier == g.endPos;
		});
		if (nonSpaces.size() > lastSpecialEndPos && specialStartPos > lastSpecialEndPos && !duplicated)
		{
			appendNewNode(out, endPosMap,
				lastSpecialEndPos * posMultiplier, specialStartPos * posMultiplier,
				str.substr(nonSpaces[lastSpecialEndPos], nonSpaces[specialStartPos] - nonSpaces[lastSpecialEndPos]));
		}
		if (specialStartPos < nonSpaces.size() && appendNewNode(out, endPosMap,
			specialStartPos * posMultiplier, nonSpaces.size() * posMultiplier,
			U16StringView{ &str[nonSpaces[specialStartPos]], n - nonSpaces[specialStartPos] }))
		{
			out.back().form = trie.value((size_t)lastChrType);
		}
	}
	lastSpecialEndPos = specialStartPos;

	curNode = curNode->fail();
	while (curNode)
	{
		if (curNode->val(trie) && !trie.hasSubmatch(curNode->val(trie)))
		{
			const Form* cand = curNode->val(trie);
			if (!insertCandidates(candidates, cand, formBase, typoPtrs, str, nonSpaces, allowedDialect)) break;
		}
		curNode = curNode->fail();
	}
	flushBranch(nonSpaces.size(), n);

	appendNewNode(out, endPosMap,
		nonSpaces.size() * posMultiplier, (nonSpaces.size() + 1) * posMultiplier, nullptr);
	out.back().endPos = nonSpaces.size() * posMultiplier;

	nonSpaces.emplace_back(n);

	removeUnconnected(ret, out, endPosMap);
	for (size_t i = 1; i < ret.size() - 1; ++i)
	{
		auto& r = ret[i];
		r.startPos = nonSpaces[r.startPos / posMultiplier] + startOffset;
		r.endPos = nonSpaces[(r.endPos + posMultiplier - 1) / posMultiplier - 1] + 1 + startOffset;
	}
	ret.back().startPos = ret.back().endPos = str.size() + startOffset;
	while (n < str.size() && isSpace(str[n])) ++n;
	return n + startOffset;
}

template<ArchType arch, bool typoTolerant>
const Form* kiwi::findForm(
	const utils::FrozenTrie<kchar_t, const Form*>& trie,
	const Form* formData,
	const KString& str
)
{
	auto* node = trie.root();
	for (auto c : str)
	{
		node = node->template nextOpt<arch>(trie, c);
		if (!node) return nullptr;
	}
	if (trie.hasSubmatch(node->val(trie))) return nullptr;
	auto ret = node->val(trie);
	if (typoTolerant)
	{
		ret = &reinterpret_cast<const TypoForm*>(ret)->form(formData);
	}
	return ret;
}

template<ArchType arch, bool typoTolerant>
pair<const Form*, size_t> kiwi::findFormWithPrefix(
	const utils::FrozenTrie<kchar_t, const Form*>& trie,
	const Form* formData,
	const KString& prefix
)
{
	auto* node = trie.root();
	size_t matchedPrefixLen = 0;
	for (auto c : prefix)
	{
		auto nnode = node->template nextOpt<arch>(trie, c);
		if (!nnode) break;
		++matchedPrefixLen;
		node = nnode;
	}

	while (!trie.hasMatch(node->val(trie)))
	{
		node = trie.firstChild(node);
		if (!node) return make_pair<const Form*, size_t>(nullptr, 0);
	}

	auto ret = node->val(trie);
	if (typoTolerant)
	{
		ret = &reinterpret_cast<const TypoForm*>(ret)->form(formData);
	}
	return make_pair(ret, matchedPrefixLen);
}

namespace kiwi
{
	template<bool typoTolerant, bool continualTypoTolerant, bool lengtheningTypoTolerant>
	struct SplitByTrieGetter
	{
		template<std::ptrdiff_t i>
		struct Wrapper
		{
			static constexpr FnSplitByTrie value = &splitByTrie<static_cast<ArchType>(i), typoTolerant, continualTypoTolerant, lengtheningTypoTolerant>;
		};
	};
}

FnSplitByTrie kiwi::getSplitByTrieFn(ArchType arch, bool typoTolerant, bool continualTypoTolerant, bool lengtheningTypoTolerant)
{
	static std::array<tp::Table<FnSplitByTrie, AvailableArch>, 8> table{
		SplitByTrieGetter<false, false, false>{},
		SplitByTrieGetter<true, false, false>{},
		SplitByTrieGetter<false, true, false>{},
		SplitByTrieGetter<true, true, false>{},
		SplitByTrieGetter<false, false, true>{},
		SplitByTrieGetter<true, false, true>{},
		SplitByTrieGetter<false, true, true>{},
		SplitByTrieGetter<true, true, true>{},
	};

	size_t idx = 0;
	if (typoTolerant) idx += 1;
	if (continualTypoTolerant) idx += 2;
	if (lengtheningTypoTolerant) idx += 4;
	return table[idx][static_cast<std::ptrdiff_t>(arch)];
}

namespace kiwi
{
	template<bool typoTolerant>
	struct FindFormGetter
	{
		template<std::ptrdiff_t i>
		struct Wrapper
		{
			static constexpr FnFindForm value = &findForm<static_cast<ArchType>(i), typoTolerant>;
		};
	};
}

FnFindForm kiwi::getFindFormFn(ArchType arch, bool typoTolerant)
{
	static std::array<tp::Table<FnFindForm, AvailableArch>, 2> table{
		FindFormGetter<false>{},
		FindFormGetter<true>{},
	};

	return table[typoTolerant ? 1 : 0][static_cast<std::ptrdiff_t>(arch)];
}

namespace kiwi
{
	template<bool typoTolerant>
	struct FindFormWithPrefixGetter
	{
		template<std::ptrdiff_t i>
		struct Wrapper
		{
			static constexpr FnFindFormWithPrefix value = &findFormWithPrefix<static_cast<ArchType>(i), typoTolerant>;
		};
	};
}

FnFindFormWithPrefix kiwi::getFindFormWithPrefixFn(ArchType arch, bool typoTolerant)
{
	static std::array<tp::Table<FnFindFormWithPrefix, AvailableArch>, 2> table{
		FindFormWithPrefixGetter<false>{},
		FindFormWithPrefixGetter<true>{},
	};

	return table[typoTolerant ? 1 : 0][static_cast<std::ptrdiff_t>(arch)];
}
