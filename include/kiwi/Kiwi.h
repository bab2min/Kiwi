/**
 * @file Kiwi.h
 * @author bab2min (bab2min@gmail.com)
 * @brief Kiwi C++ API를 담고 있는 헤더 파일
 * 
 * 
 */
#pragma once

#include <iostream>
#include <future>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include "Macro.h"
#include "Types.h"
#include "Form.h"
#include "Utils.h"
#include "Trainer.h"
#include "Trie.hpp"
#include "PatternMatcher.h"
#include "FrozenTrie.h"
#include "Knlm.h"
#include "SkipBigramModel.h"
#include "CoNgramModel.h"
#include "ThreadPool.h"
#include "WordDetector.h"
#include "TagUtils.h"
#include "LangModel.h"
#include "Joiner.h"
#include "TypoTransformer.h"

namespace kiwi
{
	//// 헤더 파일 분리를 위한 전방 선언
	struct KTrie;
	struct KGraphNode;
	struct WordInfo;
	class HSDataset;
	class GenerativeMADataset;
	struct GenerativeMAOption;
	class BpeTokenizer;

	struct HSDatasetOption
	{
		double dropoutProb = 0;
		double dropoutProbOnHistory = 0;
		double ssAugmentingProb = 0;
		double nounAugmentingProb = 0;
		double emojiAugmentingProb = 0;
		double sbAugmentingProb = 0;
		double complexDropoutProb = 0;
		double nonKeyframeProb = 1;
		size_t generateUnlikelihoods = (size_t)-1;
	};

	namespace cmb
	{ 
		class CompiledRule; 
		struct Result;
		struct LeftScan;
	}

	template<class Ty> class RaggedVector;
	////

	inline uint32_t getDefaultMorphemeId(POSTag tag)
	{
		return (uint32_t)clearIrregular(tag) + 1;
	}

	struct AnalyzeOption
	{
		/**
		* @brief 형태소 분석 시 매칭 옵션
		*/
		Match match = Match::allWithNormalizing | Match::oovChrModel;

		/**
		* @brief 분석 결과에서 제외할 형태소 목록
		*/
		const std::unordered_set<const Morpheme*>* blocklist = nullptr;

		/**
		* @brief 열린 결말 허용 여부
		*/
		bool openEnding = false;

		/**
		* @brief 분석에 허용할 방언을 설정한다. 기본값은 표준어만 허용하는 `Dialect::standard`이다. 여러 방언을 허용하려면 비트 OR 연산자로 조합해서 설정할 수 있다.
		*/
		Dialect allowedDialects = Dialect::standard;

		/**
		* @brief 방언에 적용할 페널티 비용.
		*/
		float dialectCost = 3.f;

		/**
		* @brief 오타 교정에 사용할 PreparedTypoTransformer 객체
		* 이 객체는 TypoTransformer::prepare(true)로 생성되어야 한다.
		* allowedDialects에 방언을 포함하고 있고, typoTransformer가 nullptr인 경우 자동으로 getDefaultPreparedTypoSet(DefaultTypoSet::dialect)에서 생성된 PreparedTypoTransformer가 사용된다.
		*/
		const PreparedTypoTransformer* typoTransformer = nullptr;

		/**
		* @brief 오타 교정 시 허용할 최대 비용 임계값
		*/
		float typoThreshold = 2.5f;

		AnalyzeOption() = default;
		AnalyzeOption(Match m, 
			const std::unordered_set<const Morpheme*>* bl = nullptr, 
			bool oe = false,
			Dialect ad = Dialect::standard,
			float dc = 3.f,
			const PreparedTypoTransformer* tt = nullptr,
			float tth = 2.5f
		)
		: match{ m }, blocklist{ bl }, openEnding{ oe }, allowedDialects{ ad }, dialectCost{ dc }, typoTransformer{ tt }, typoThreshold{ tth }
		{}

		AnalyzeOption withMatch(Match m) const
		{
			AnalyzeOption copy = *this;
			copy.match = m;
			return copy;
		}

		AnalyzeOption withTypoTransformer(const PreparedTypoTransformer* tt, float typoThreshold = 2.5f) const
		{
			AnalyzeOption copy = *this;
			copy.typoTransformer = tt;
			copy.typoThreshold = typoThreshold;
			return copy;
		}
	};

	struct MorphemeDef
	{
		POSTag tag = POSTag::unknown;
		uint8_t senseId = 0;
		Dialect dialect = Dialect::standard;

		MorphemeDef() = default;
		MorphemeDef(POSTag t, uint8_t s = 0, Dialect d = Dialect::standard)
			: tag{ t }, senseId{ s }, dialect{ d }
		{}
	};

	static constexpr uint8_t undefSenseId = (uint8_t)-1;

	struct KiwiConfig
	{
		bool integrateAllomorph = true;
		float cutOffThreshold = 8;
		float oovRuleScale = 4;
		float oovRuleBias = 4;
		float oovChrBias = 0;
		float oovGlobalWeight = 35;
		float oovLocalWeight = 3;
		float oovGlobalMinFreq = 4;
		float spacePenalty = 7;
		float typoCostWeight = 6;
		uint32_t maxUnkFormSize = 6;
		uint32_t maxUnkFormSizeFollowedByJClass = (uint32_t)-1;
		uint32_t spaceTolerance = 0;
		float oovCutOffThreshold = 5;
		float oovTotalSmoothness = 0.1f;

		void validate() const;
	};

	struct MorphGraphEdge
	{
		uint32_t from = 0, to = 0;
		float typoCost = 0;
		std::vector<std::pair<std::u16string, POSTag>> morphs;
	};

	/**
	 * @brief 주어진 텍스트의 유효한 형태소 분석 결과 전부를 그래프 형태로 나타내는 구조체
	 */
	struct MorphGraph
	{
		uint32_t numStates = 0;
		/** 상태별로 (해당 상태에서 시작하는 간선의 원문 시작 위치, 해당 상태에서 끝나는 간선의 원문 끝 위치)(char16_t 단위)를 담은 벡터.*/
		std::vector<std::pair<uint32_t, uint32_t>> statePositions;
		std::vector<MorphGraphEdge> edges;
		std::vector<TokenResult> topPaths; /**< MorphGraphOption::topN > 0이면 같은 격자에서 찾은 상위 분석(analyze와 같은 결과) */
	};

	struct MorphGraphOption
	{
		size_t maxUnkSpanSize = 0; /**< 한글 음절만으로 된 구간을 위치와 상관없이 미등록어(UN)로 볼 최대 길이(글자 수). 0이면 Kiwi가 만든 미등록어 노드만 쓴다. 미등록어의 품사는 쓰는 쪽이 정한다. */
		size_t maxUnkSpanSizeWithSpace = 0; /**< 공백을 낀 구간, 로마자·숫자가 섞인 구간을 미등록어(UN)로 볼 최대 길이(공백을 뺀 글자 수) */
		size_t topN = 0; /**< 0보다 크면 그래프를 만든 격자에서 상위 topN개 분석도 찾아 MorphGraph::topPaths에 담는다 */
	};

	/**
	 * @brief 실제 형태소 분석을 수행하는 클래스.
	 * 
	 */
	class Kiwi
	{
		friend class KiwiBuilder;
		template<class LangModel> friend struct BestPathFinder;
		template<class WordLL, class> friend struct PathEvaluator;
		template<class LmState> friend struct MorphemeEvaluator;
		friend class cmb::AutoJoiner;
		template<template<ArchType> class LmState> friend struct NewAutoJoinerGetter;

		KiwiConfig globalConfig;

		float continualTypoCost = INFINITY;
		float lengtheningTypoCost = INFINITY;

		TagSequenceScorer tagScorer;
		Dialect enabledDialects = Dialect::standard;

		Vector<Form> forms;
		Vector<const Morpheme*> formCandidates; /**< forms의 후보 형태소 목록이 가리키는 배열 */
		Vector<Morpheme> morphemes;
		Vector<const Morpheme*> morphemeChunks; /**< morphemes의 조각 목록이 가리키는 배열 */
		KString typoPool;
		Vector<size_t> typoPtrs;
		Vector<TypoForm> typoForms;
		utils::FrozenTrie<kchar_t, const Form*> formTrie;
		std::shared_ptr<lm::ILangModel> langMdl;
		std::shared_ptr<lm::CoNgramModelBase> nounChrMdl;
		std::shared_ptr<cmb::CompiledRule> combiningRule;
		std::unique_ptr<utils::ThreadPool> pool;
		
		const Morpheme* getDefaultMorpheme(POSTag tag) const;

		ArchType selectedArch = ArchType::none;
		void* dfSplitByTrie = nullptr;
		void* dfFindForm = nullptr;
		void* dfFindFormWithPrefix = nullptr;
		void* dfFindBestPath = nullptr;
		void* dfNewJoiner = nullptr;
	
	public:
		enum class SpecialMorph {
			singleQuoteOpen = 0,
			singleQuoteClose,
			singleQuoteNA,
			doubleQuoteOpen,
			doubleQuoteClose,
			doubleQuoteNA,
			parenthesisOpen,
			parenthesisClose,
			max,
		};

	private:
		std::array<uint32_t, static_cast<size_t>(SpecialMorph::max)> specialMorphIds = { { 0, } };

		template<class Str, class Pretokenized, class ...Rest>
		auto _asyncAnalyze(Str&& str, Pretokenized&& pt, const std::optional<KiwiConfig>& overrideConfig, Rest&&... args) const;

		template<class Str, class Pretokenized, class ...Rest>
		auto _asyncAnalyzeEcho(Str&& str, Pretokenized&& pt, const std::optional<KiwiConfig>& overrideConfig, Rest&&... args) const;

		template<class ChunkNodesCallback>
		std::vector<TokenResult> analyzeWithNodes(const std::u16string& str, size_t topN, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized, const KiwiConfig& config,
			KString& normalizedStr, Vector<uint32_t>& positionTable, ChunkNodesCallback&& chunkNodesCallback) const;

		static std::vector<PretokenizedSpan> mapPretokenizedSpansToU16(const std::vector<PretokenizedSpan>& orig, const std::vector<size_t>& bytePositions);

	public:

		/**
		 * @brief 빈 Kiwi 객체를 생성한다.
		 * 
		 * @note 이 생성자는 기본 생성자로 이를 통해 생성된 객체는 바로 형태소 분석에 사용할 수 없다.
		 * kiwi::KiwiBuilder 를 통해 생성된 객체만이 형태소 분석에 사용할 수 있다.
		 */
		Kiwi(ArchType arch = ArchType::default_, 
			const std::shared_ptr<lm::ILangModel>& _langMdl = {}, 
			bool typoTolerant = false, 
			bool continualTypoTolerant = false, 
			bool lengtheningTypoTolerant = false);

		~Kiwi();

		Kiwi(const Kiwi&) = delete;

		Kiwi(Kiwi&&) noexcept;

		Kiwi& operator=(const Kiwi&) = delete;

		Kiwi& operator=(Kiwi&&);

		/**
		 * @brief 현재 Kiwi 객체가 형태소 분석을 수행할 준비가 되었는지를 알려준다.
		 * 
		 * @return 형태소 분석 준비가 완료된 경우 true를 반환한다.
		 * 
		 * @note 기본 생성자를 통해 생성된 경우 언제나 `ready() == false`이며,
		 * `kiwi::KiwiBuilder`를 통해 생성된 경우 `ready() == true`이다.
		 */
		bool ready() const { return !forms.empty(); }

		ArchType archType() const { return selectedArch; }

		ModelType modelType() const { return langMdl ? langMdl->getType() : ModelType::none; }

		/**
		 * @brief 현재 Kiwi 객체가 오타 교정 기능이 켜진 상태로 생성되었는지 알려준다.
		 * 
		 * @return 오타 교정 기능이 켜진 경우 true를 반환한다.
		 */
		bool isTypoTolerant() const { return !typoForms.empty(); }

		/**
		 * @brief 
		 * 
		 * @param str 
		 * @param option 
		 * @return TokenResult 
		 */
		TokenResult analyze(const std::u16string& str, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const
		{
			return analyze(str, 1, option, pretokenized, overrideConfig)[0];
		}

		/**
		 * @brief 
		 * 
		 * @param str 
		 * @param option 
		 * @return TokenResult 
		 */
		TokenResult analyze(const std::string& str, AnalyzeOption option, 
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const
		{
			std::vector<size_t> bytePositions;
			auto u16str = utf8To16(str, bytePositions);
			return analyze(u16str, option, mapPretokenizedSpansToU16(pretokenized, bytePositions), overrideConfig);
		}

		/**
		 * @brief 
		 * 
		 * @param str 
		 * @param topN 
		 * @param option 
		 * @return std::vector<TokenResult> 
		 */
		std::vector<TokenResult> analyze(const std::u16string& str, size_t topN, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		/**
		 * @brief 
		 * 
		 * @param str 
		 * @param topN 
		 * @param option 
		 * @return std::vector<TokenResult> 
		 */
		std::vector<TokenResult> analyze(const std::string& str, size_t topN, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const
		{
			std::vector<size_t> bytePositions;
			auto u16str = utf8To16(str, bytePositions);
			return analyze(u16str, topN, option, mapPretokenizedSpansToU16(pretokenized, bytePositions), overrideConfig);
		}

		/**
		 * @brief 주어진 텍스트로부터 생성 가능한 모든 형태소를 담는 '형태 그래프'를 생성하여 반환한다.
		 *
		 * @param str 분석할 문자열
		 * @param option 분석 옵션
		 * @param graphOption 형태 그래프 생성 옵션
		 * @param overrideConfig 분석 옵션을 재정의할 KiwiConfig 객체. 빈 값이면 globalConfig를 사용한다.
		 * 
		 * @note 이 함수는 analyze로 형태소 분석을 할때와 동일한 과정을 거치지만, graphOption.topN이 0이면 언어 모델을 이용한 최적 경로 탐색은 수행하지 않는다.
		 따라서 형태소 분석보다 빠르게 수행되며, 생성된 형태 그래프를 이용하여 다양한 분석을 수행할 수 있다.
		 graphOption.topN > 0이면 같은 격자에서 상위 분석을 찾아 MorphGraph::topPaths에 담는다(analyze(str, topN, option)과 같은 결과).
		 */
		MorphGraph buildMorphGraph(const std::u16string& str, AnalyzeOption option,
			const MorphGraphOption& graphOption = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		/**
		 * @brief 
		 * 
		 * @param str 
		 * @param topN 
		 * @param option
		 * @return std::future<std::vector<TokenResult>> 
		 */
		std::future<std::vector<TokenResult>> asyncAnalyze(const std::string& str, size_t topN, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<std::vector<TokenResult>> asyncAnalyze(std::string&& str, size_t topN, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		std::future<TokenResult> asyncAnalyze(const std::string& str, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<TokenResult> asyncAnalyze(std::string&& str, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<std::pair<TokenResult, std::string>> asyncAnalyzeEcho(std::string&& str, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		std::future<std::vector<TokenResult>> asyncAnalyze(const std::u16string& str, size_t topN, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<std::vector<TokenResult>> asyncAnalyze(std::u16string&& str, size_t topN, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		std::future<TokenResult> asyncAnalyze(const std::u16string& str, AnalyzeOption option,
			const std::vector<PretokenizedSpan>& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<TokenResult> asyncAnalyze(std::u16string&& str, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;
		std::future<std::pair<TokenResult, std::u16string>> asyncAnalyzeEcho(std::u16string&& str, AnalyzeOption option,
			std::vector<PretokenizedSpan>&& pretokenized = {},
			const std::optional<KiwiConfig>& overrideConfig = {}
		) const;

		/**
		 * @brief 
		 * 
		 * @tparam ReaderCallback 
		 * @tparam ResultCallback 
		 * @param topN 
		 * @param reader 
		 * @param resultCallback 
		 * @param option 
		 */
		template<class ReaderCallback, class ResultCallback>
		void analyze(size_t topN, ReaderCallback&& reader, ResultCallback&& resultCallback, 
			AnalyzeOption option, const std::optional<KiwiConfig>& overrideConfig = {}
		) const
		{
			// Before anything is queued: a throw below would leave queued analyses reading a freed `config`.
			if (topN == 0)
			{
				throw std::invalid_argument{ "`topN` should be > 0." };
			}

			if (pool)
			{
				auto config = overrideConfig.value_or(globalConfig);
				bool stop = false;
				std::deque<std::future<std::vector<TokenResult>>> futures;
				for (size_t i = 0; i < pool->size() * 2; ++i)
				{
					auto ustr = reader();
					if (ustr.empty())
					{
						stop = true;
						break;
					}
					futures.emplace_back(pool->enqueue([=, ustr = std::move(ustr), &config](size_t tid)
					{
						return analyze(ustr, topN, option, {}, config);
					}));
				}

				while (!futures.empty())
				{
					resultCallback(futures.front().get());
					futures.pop_front();
					if (!stop)
					{
						auto ustr = reader();
						if (ustr.empty())
						{
							stop = true;
							continue;
						}
						futures.emplace_back(pool->enqueue([=, ustr = std::move(ustr), &config](size_t tid)
						{
							return analyze(ustr, topN, option, {}, config);
						}));
					}
				}
			}
			else
			{
				while(1)
				{
					auto ustr = reader();
					if (ustr.empty()) break;
					resultCallback(analyze(ustr, topN, option, {}, overrideConfig));
				}
			}
		}

		/**
		 * @brief
		 *
		 * @param str
		 * @param matchOptions
		 * @param tokenizedResultOut
		 * @return std::vector<pair<size_t, size_t>>
		 */
		std::vector<std::pair<size_t, size_t>> splitIntoSents(
			const std::u16string& str, 
			Match matchOptions = Match::allWithNormalizing, 
			TokenResult* tokenizedResultOut = nullptr
		) const;

		/**
		 * @brief
		 *
		 * @param str
		 * @param matchOptions
		 * @param tokenizedResultOut
		 * @return std::vector<pair<size_t, size_t>>
		 */
		std::vector<std::pair<size_t, size_t>> splitIntoSents(
			const std::string& str,
			Match matchOptions = Match::allWithNormalizing,
			TokenResult* tokenizedResultOut = nullptr
		) const;

		/**
		 * @brief 입력 텍스트의 띄어쓰기를 교정하여 반환한다.
		 *
		 * @param str 띄어쓰기를 교정할 텍스트
		 * @param resetWhitespace true인 경우 이미 띄어쓰기된 부분을 붙이는 교정도 적극적으로 수행한다.
		 * false인 경우 붙어 있는 단어를 띄어쓰는 교정 위주로 수행한다.
		 * @return 띄어쓰기가 교정된 텍스트
		 *
		 * @note 이 기능은 형태소 분석에 기반하므로 형태소 중간에 공백이 삽입된 경우 결과가 부정확할 수 있다.
		 * 이 경우 `KiwiConfig::spaceTolerance`를 조절하여 형태소 내 공백을 무시하거나,
		 * `resetWhitespace`를 true로 설정하면 결과를 개선할 수 있다.
		 */
		std::u16string space(const std::u16string& str, bool resetWhitespace = false) const;

		/**
		 * @brief 입력 텍스트의 띄어쓰기를 교정하여 반환한다. (UTF-8 버전)
		 *
		 * @param str 띄어쓰기를 교정할 텍스트
		 * @param resetWhitespace true인 경우 이미 띄어쓰기된 부분을 붙이는 교정도 적극적으로 수행한다.
		 * @return 띄어쓰기가 교정된 텍스트
		 *
		 * @sa `kiwi::Kiwi::space`
		 */
		std::string space(const std::string& str, bool resetWhitespace = false) const;

		/**
		 * @brief 여러 텍스트 조각을 하나로 합치되, 문맥을 고려해 적절한 공백을 사이에 삽입한다.
		 *
		 * @param textChunks 합칠 텍스트 조각들의 목록. 각 조각의 앞뒤 공백은 제거된다.
		 * @param insertNewLines 조각 사이에 공백 대신 줄바꿈을 삽입할지 여부.
		 * 비어있는 경우 줄바꿈을 사용하지 않고 공백만을 사용한다.
		 * 비어있지 않으면서 크기가 `textChunks.size() - 1`보다 작은 경우, 값이 모자라는 지점에서
		 * 결합을 중단하므로 그 뒤의 조각들은 결과에 포함되지 않는다.
		 * @param spaceInsertionsOut nullptr이 아닌 경우 조각 사이마다 공백이 삽입되었는지 여부를 기록한다.
		 * 기록되는 원소의 개수는 결합이 중단되지 않은 경우 `textChunks.size() - 1`이다.
		 * @return 조각들이 합쳐진 텍스트
		 *
		 * @note 공백 삽입 여부는 공백을 넣은 경우와 넣지 않은 경우를 각각 분석하여
		 * 언어 모델 점수가 더 높은 쪽을 선택하는 방식으로 결정된다.
		 */
		std::u16string glue(const std::vector<std::u16string>& textChunks,
			const std::vector<uint8_t>& insertNewLines = {},
			std::vector<uint8_t>* spaceInsertionsOut = nullptr
		) const;

		/**
		 * @brief 여러 텍스트 조각을 하나로 합치되, 문맥을 고려해 적절한 공백을 사이에 삽입한다. (UTF-8 버전)
		 *
		 * @param textChunks 합칠 텍스트 조각들의 목록. 각 조각의 앞뒤 공백은 제거된다.
		 * @param insertNewLines 조각 사이에 공백 대신 줄바꿈을 삽입할지 여부.
		 * @param spaceInsertionsOut nullptr이 아닌 경우 조각 사이마다 공백이 삽입되었는지 여부를 기록한다.
		 * @return 조각들이 합쳐진 텍스트
		 *
		 * @sa `kiwi::Kiwi::glue`
		 */
		std::string glue(const std::vector<std::string>& textChunks,
			const std::vector<uint8_t>& insertNewLines = {},
			std::vector<uint8_t>* spaceInsertionsOut = nullptr
		) const;


		template<class LmState>
		cmb::AutoJoiner newJoinerImpl() const;

		/**
		 * @brief 형태소들을 결합하여 텍스트로 복원해주는 작업을 수행하는 AutoJoiner를 반환한다.
		 * 
		 * @param lmSearch 결합 전에 언어 모델을 이용하여 최적의 형태소를 탐색하여 사용한다.
		 * @return 새 AutoJoiner 인스턴스
		 * 
		 * @sa kiwi::cmb::AutoJoiner
		 */
		cmb::AutoJoiner newJoiner(bool lmSearch = true) const;

		/**
		 * @brief `TokenInfo::typoFormId`로부터 실제 오타 형태를 복원한다.
		 * 
		 * @param typoFormId analyze함수의 리턴으로 반환된 TokenInfo 내의 typoFormId 값
		 * @return 복원된 오타의 형태
		 */
		std::u16string getTypoForm(size_t typoFormId) const;

		size_t morphToId(const Morpheme* morph) const
		{
			if (!morph || morph < morphemes.data()) return -1;
			return morph - morphemes.data();
		}

		size_t getSpecialMorphId(SpecialMorph type) const
		{
			return specialMorphIds[static_cast<size_t>(type)];
		}

		SpecialMorph determineSpecialMorphType(size_t morphId) const
		{
			for (size_t i = 0; i < specialMorphIds.size(); ++i)
			{
				if (morphId == specialMorphIds[i]) return static_cast<SpecialMorph>(i);
			}
			return SpecialMorph::max;
		}

		size_t getMorphemeSize() const { return morphemes.size(); }

		const Morpheme* idToMorph(size_t morphId) const
		{
			if (morphId >= morphemes.size()) return nullptr;
			return &morphemes[morphId];
		}

		size_t getNumThreads() const
		{
			return pool ? pool->size() : 1;
		}

		utils::ThreadPool* getThreadPool() const
		{
			return pool.get();
		}

		const KiwiConfig& getGlobalConfig() const
		{
			return globalConfig;
		}

		void setGlobalConfig(const KiwiConfig& config)
		{
			config.validate();
			globalConfig = config;
		}

		const lm::ILangModel* getLangModel() const
		{
			return langMdl.get();
		}

		/**
		* @brief 형태소 사전에서 주어진 형태소를 찾는다.
		* @param form 형태소의 형태
		* @param tag 형태소의 품사 태그. POSTag::unknown을 지정하면 품사 태그를 무시하고 검색한다.
		* @param senseId 형태소의 의미 번호. `undefSenseId`을 지정하면 의미 번호를 무시하고 검색한다.
		* @return 주어진 형태소를 찾은 경우 해당 형태소의 포인터를 반환하고, 찾지 못한 경우 nullptr를 반환한다.
		*/
		const Morpheme* findMorpheme(std::u16string_view form, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const;

		size_t findMorphemeId(std::u16string_view form, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const
		{
			const Morpheme* morph = findMorpheme(form, tag, senseId);
			if (!morph) return -1;
			return morphToId(morph);
		}

		void findMorphemes(std::vector<const Morpheme*>& ret, std::u16string_view s, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const;
		std::vector<const Morpheme*> findMorphemes(std::u16string_view s, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const;

		size_t findMorphemesWithPrefix(const Morpheme** out, size_t size, std::u16string_view s, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const;
		std::vector<const Morpheme*> findMorphemesWithPrefix(size_t size, std::u16string_view s, POSTag tag = POSTag::unknown, uint8_t senseId = undefSenseId) const;
	};

	/**
	 * @brief 형태소 분석에 사용될 사전을 관리하고, 
	 * 사전을 바탕으로 실제 형태소 분석을 수행하는 Kiwi의 인스턴스를 생성하는 클래스.
	 * 
	 */
	class KiwiBuilder
	{
		Vector<FormRaw> forms;
		Vector<MorphemeRaw> morphemes;
		UnorderedMap<KString, size_t> formMap;
		std::shared_ptr<lm::ILangModel> langMdl;
		std::shared_ptr<lm::CoNgramModelBase> nounChrMdl;
		std::shared_ptr<cmb::CompiledRule> combiningRule;
		WordDetector detector;
		Map<int, int> ruleProfilingCnt;

		size_t numThreads = 0;
		BuildOption options = BuildOption::none;
		ModelType modelType = ModelType::none;
		Dialect enabledDialects = Dialect::standard;
		ArchType archType = ArchType::none;

	public:
		struct ModelBuildArgs
		{
			std::string morphemeDef;
			std::vector<std::string> corpora;
			size_t minMorphCnt = 10;
			size_t lmOrder = 4;
			std::vector<size_t> lmMinCnts = { 1 };
			size_t numWorkers = 1;
			size_t sbgSize = 1000000;
			double sbgEpochs = 10;
			size_t sbgEvalSetRatio = 20;
			size_t sbgMinCount = 150;
			size_t sbgMinCoCount = 20;
			bool useLmTagHistory = true;
			bool quantizeLm = true;
			bool compressLm = true;
			float dropoutSampling = 0.05f;
			float dropoutProb = 0.15f;
		};

		/**
		 * @brief 모델 파일을 읽기 위한 스트림 제공자 함수 타입.
		 * 파일명을 입력받아 해당 파일의 내용을 읽을 수 있는 스트림을 반환한다.
		 */
		using StreamProvider = std::function<std::unique_ptr<std::istream>(const std::string& filename)>;

	private:
		using MorphemeMap = UnorderedMap<std::tuple<KString, uint8_t, POSTag>, std::pair<size_t, size_t>>;

		template<class VocabTy>
		std::unique_ptr<lm::KnLangModelBase> buildKnLM(const ModelBuildArgs& args, size_t lmVocabSize, MorphemeMap& morphMap) const;

		void loadMorphBin(std::istream& is);
		void saveMorphBin(std::ostream& os) const;
		FormRaw& addForm(const KString& form);
		size_t addForm(Vector<FormRaw>& newForms, UnorderedMap<KString, size_t>& newFormMap, const KString& form) const;

		
		void initMorphemes();

		template<class Fn>
		MorphemeMap loadMorphemesFromTxt(std::istream& is, Fn&& filter);

		MorphemeMap restoreMorphemeMap(bool separateDefaultMorpheme = false) const;

		template<class VocabTy>
		void _addCorpusTo(RaggedVector<VocabTy>& out, std::istream& is, MorphemeMap& morphMap, 
			double splitRatio, RaggedVector<VocabTy>* splitOut,
			UnorderedMap<std::pair<KString, POSTag>, size_t>* oovDict = nullptr,
			const UnorderedMap<std::pair<KString, POSTag>, Vector<std::pair<KString, POSTag>>>* transform = nullptr) const;

		void addCorpusTo(RaggedVector<uint8_t>& out, std::istream& is, MorphemeMap& morphMap, 
			double splitRatio = 0, RaggedVector<uint8_t>* splitOut = nullptr,
			UnorderedMap<std::pair<KString, POSTag>, size_t>* oovDict = nullptr,
			const UnorderedMap<std::pair<KString, POSTag>, Vector<std::pair<KString, POSTag>>>* transform = nullptr) const;
		void addCorpusTo(RaggedVector<uint16_t>& out, std::istream& is, MorphemeMap& morphMap, 
			double splitRatio = 0, RaggedVector<uint16_t>* splitOut = nullptr,
			UnorderedMap<std::pair<KString, POSTag>, size_t>* oovDict = nullptr,
			const UnorderedMap<std::pair<KString, POSTag>, Vector<std::pair<KString, POSTag>>>* transform = nullptr) const;
		void addCorpusTo(RaggedVector<uint32_t>& out, std::istream& is, MorphemeMap& morphMap, 
			double splitRatio = 0, RaggedVector<uint32_t>* splitOut = nullptr,
			UnorderedMap<std::pair<KString, POSTag>, size_t>* oovDict = nullptr,
			const UnorderedMap<std::pair<KString, POSTag>, Vector<std::pair<KString, POSTag>>>* transform = nullptr) const;
		void addCorpusTo(RaggedVector<int32_t>& out, std::istream& is, MorphemeMap& morphMap,
			double splitRatio = 0, RaggedVector<int32_t>* splitOut = nullptr,
			UnorderedMap<std::pair<KString, POSTag>, size_t>* oovDict = nullptr,
			const UnorderedMap<std::pair<KString, POSTag>, Vector<std::pair<KString, POSTag>>>* transform = nullptr) const;
		void updateForms();
		void updateMorphemes(size_t vocabSize = 0);

		size_t findMorpheme(U16StringView form, POSTag tag, uint8_t senseId = undefSenseId) const;

		std::pair<uint32_t, bool> addWord(U16StringView newForm, MorphemeDef def,
			float score, size_t origMorphemeId, size_t lmMorphemeId);
		std::pair<uint32_t, bool> addWord(const std::u16string& newForm, MorphemeDef def,
			float score, size_t origMorphemeId, size_t lmMorphemeId);
		std::pair<uint32_t, bool> addWord(U16StringView form, MorphemeDef def = POSTag::nnp,
			float score = 0);
		std::pair<uint32_t, bool> addWord(U16StringView newForm, MorphemeDef def,
			float score, U16StringView origForm, uint8_t origSenseId = undefSenseId);

		template<class U16>
		bool addPreAnalyzedWord(U16StringView form,
			const std::vector<std::tuple<U16, POSTag, uint8_t>>& analyzed,
			std::vector<std::pair<size_t, size_t>> positions = {},
			float score = 0, Dialect dialect = Dialect::standard
		);

		void addCombinedMorpheme(
			Vector<FormRaw>& newForms,
			UnorderedMap<KString, size_t>& newFormMap,
			Vector<MorphemeRaw>& newMorphemes,
			UnorderedMap<size_t, Vector<uint32_t>>& newFormCands,
			size_t leftId,
			size_t rightId,
			const cmb::Result& r,
			Map<int, int>* ruleProfilingCnt = nullptr
		) const;

		void addCombinedMorphemes(
			Vector<FormRaw>& newForms,
			UnorderedMap<KString, size_t>& newFormMap,
			Vector<MorphemeRaw>& newMorphemes,
			UnorderedMap<size_t, Vector<uint32_t>>& newFormCands,
			size_t leftId,
			size_t rightId,
			size_t ruleId,
			const KString& leftForm,
			const cmb::LeftScan& leftScan,
			const cmb::LeftScan& leftScanA,
			Map<int, int>* ruleProfilingCnt = nullptr
		) const;

		void buildCombinedMorphemes(
			Vector<FormRaw>& newForms,
			UnorderedMap<KString, size_t>& newFormMap,
			Vector<MorphemeRaw>& newMorphemes,
			UnorderedMap<size_t, Vector<uint32_t>>& newFormCands,
			Map<int, int>* ruleProfilingCnt = nullptr
		) const;

		void addAllomorphsToRule();

		std::array<uint32_t, static_cast<size_t>(Kiwi::SpecialMorph::max)> getSpecialMorphs() const;

	public:

		/**
		 * @brief 주어진 모델 경로로부터 모델의 타입을 추정한다.
		 */
		static ModelType getModelType(const StreamProvider& provider, bool largest = false);

		/**
		 * @brief KiwiBuilder의 기본 생성자
		 *
		 * @note 이 생성자로 생성된 경우 `ready() == false`인 상태이므로 유효한 Kiwi 객체를 생성할 수 없다.
		 */
		KiwiBuilder();

		~KiwiBuilder();

		KiwiBuilder(const KiwiBuilder&);

		KiwiBuilder(KiwiBuilder&&) noexcept;

		KiwiBuilder& operator=(const KiwiBuilder&);

		KiwiBuilder& operator=(KiwiBuilder&&);

		/**
		 * @brief KiwiBuilder를 raw 데이터로부터 생성한다.
		 *
		 *
		 * @note 이 함수는 현재 내부적으로 기본 모델 구축에 쓰인다.
		 * 추후 공개 데이터로도 쉽게 직접 모델을 구축할 수 있도록 개선된 API를 제공할 예정.
		 */
		KiwiBuilder(const ModelBuildArgs& args);

		/**
		 * @brief 기본 모델로부터 확장 모델을 학습하여 생성한다.
		 */
		KiwiBuilder(const std::string& modelPath, const ModelBuildArgs& args);

		/**
		 * @brief KiwiBuilder를 스트림 제공자를 통해 모델 파일로부터 생성한다.
		 *
		 * @param streamProvider 파일명을 받아 해당 모델 파일의 스트림을 반환하는 함수 객체.
		 *                       이를 통해 파일 시스템 외에도 바이트 배열, 리소스 등 다양한 소스에서 모델을 읽을 수 있다.
		 * @param numThreads 모델 및 형태소 분석에 사용할 스레드 개수. 
		 *                   0일 경우 async를 지원하지 않는 단일 스레드에서 동작하며, 1 이상일 경우 지정한 개수만큼 worker 스레드를 생성하여 async가 지원된다.
		 *                   기본값은 -1으로 이 경우 시스템의 CPU 코어 개수를 탐지하여 이 값을 numThreads값으로 설정한다.
		 * @param options 생성 옵션. `kiwi::BuildOption`을 참조
		 * @param modelType 모델의 타입. ModelType::none으로 지정한 경우 streamProvider를 통해 모델 파일을 읽어 모델의 타입을 추정한다.
		 * @param enabledDialects 활성화할 방언. 기본값은 Dialect::standard로 표준어만 활성화한다.
		 */
		KiwiBuilder(StreamProvider streamProvider, 
			size_t numThreads = -1, 
			BuildOption options = BuildOption::default_, 
			ModelType modelType = ModelType::none,
			Dialect enabledDialects = Dialect::standard);

		/**
		 * @brief KiwiBuilder를 모델 파일로부터 생성한다.
		 *
		 * @param modelPath 모델이 위치한 경로
		 * @param numThreads 모델 및 형태소 분석에 사용할 스레드 개수. 
		 *                   0일 경우 async를 지원하지 않는 단일 스레드에서 동작하며, 1 이상일 경우 지정한 개수만큼 worker 스레드를 생성하여 async가 지원된다.
		 *                   기본값은 -1으로 이 경우 시스템의 CPU 코어 개수를 탐지하여 이 값을 numThreads값으로 설정한다.
		 * @param options 생성 옵션. `kiwi::BuildOption`을 참조
		 * @param modelType 모델의 타입. ModelType::none으로 지정한 경우 modelPath로부터 모델의 타입을 추정한다.
		 * @param enabledDialects 활성화할 방언. 기본값은 Dialect::standard로 표준어만 활성화한다.
		 */
		KiwiBuilder(const std::string& modelPath, 
			size_t numThreads = -1, 
			BuildOption options = BuildOption::default_, 
			ModelType modelType = ModelType::none,
			Dialect enabledDialects = Dialect::standard);

		/**
		 * @brief 현재 KiwiBuilder 객체가 유효한 분석 모델을 로딩한 상태인지 알려준다.
		 *
		 * @return 유효한 상태면 true를 반환한다. 기본 생성자로 생성한 경우 `ready() == false`이며,
		 * 다른 생성자로 생성한 경우는 `ready() == true`이다.
		 */
		bool ready() const
		{
			return !!langMdl;
		}

		void saveModel(const std::string& modelPath) const;

		/**
		 * @brief 사전에 새로운 형태소를 추가한다. 이미 동일한 형태소가 있는 경우는 무시된다.
		 *
		 * @param form 새로운 형태소의 형태
		 * @param def 품사 태그, 의미 번호, 방언 등을 포함하는 형태소 정의. 기본값은 `POSTag::nnp`(고유명사)이다.
		 * @param score 페널티 점수. 이에 대한 자세한 설명은 하단의 note 참조.
		 * @return 추가된 형태소의 ID와 성공 여부를 pair로 반환한다. `form/tag` 형태소가 이미 존재하는 경우 추가에 실패한다.
		 * @note 이 방법으로 추가된 형태소는 언어모델 탐색에서 어휘 사전 외 토큰(OOV 토큰)으로 처리된다.
		 * 이 방법으로 추가된 형태소는 항상 분석 과정에서 최우선으로 탐색되지는 않으므로 최상의 결과를 위해서는 `score` 값을 조절할 필요가 있다.
		 * `score` 값을 높게 설정할수록 다른 후보들과의 경쟁에서 이 형태소가 더 높은 점수를 받아 최종 분석 결과에 노출될 가능성이 높아진다.
		 * 만약 이 방법으로 추가된 형태소가 원치 않는 상황에서 과도하게 출력되는 경우라면 `score`를 더 작은 값으로,
		 * 반대로 원하는 상황에서도 출력되지 않는 경우라면 `score`를 더 큰 값으로 조절하는 게 좋다.
		 * @note `form`에 포함된 보이지 않는 서식 문자(U+200B 등)는 제거된 뒤 등록된다.
		 */
		std::pair<uint32_t, bool> addWord(const std::u16string& form, MorphemeDef def = POSTag::nnp,
			float score = 0);
		std::pair<uint32_t, bool> addWord(const char16_t* form, MorphemeDef def = POSTag::nnp,
			float score = 0);

		/**
		 * @brief 사전에 기존 형태소의 변이형을 추가한다. 이미 동일한 형태소가 있는 경우는 무시된다.
		 *
		 * @param newForm 새로운 형태
		 * @param def 품사 태그, 의미 번호, 방언 등을 포함하는 형태소 정의
		 * @param score 새로운 형태의 페널티 점수. 이에 대한 자세한 설명은 하단의 `addWord`함수의 note 참조.
		 * @param origForm 기존 형태
		 * @return 추가된 형태소의 ID와 성공 여부를 pair로 반환한다. `newForm/tag` 형태소가 이미 존재하는 경우 추가에 실패한다.
		 * @exception kiwi::UnknownMorphemeException `origForm/tag`에 해당하는 형태소가 없을 경우 예외를 발생시킨다.
		 * @note 이 방법으로 추가된 형태소는 언어모델 탐색 과정에서 `origForm/tag` 토큰으로 처리된다.
		 */
		std::pair<uint32_t, bool> addWord(const std::u16string& newForm, MorphemeDef def,
			float score, const std::u16string& origForm);
		std::pair<uint32_t, bool> addWord(const char16_t* newForm, MorphemeDef def,
			float score, const char16_t* origForm);

		/**
		 * @brief 사전에 기분석 형태소열을 추가한다. 이미 동일한 기분석 형태소열이 있는 경우는 무시된다.
		 *
		 * @param form 분석될 문자열 형태
		 * @param analyzed `form` 문자열이 입력되었을 때, 이의 분석결과로 내놓을 형태소의 배열(tuple<형태, 품사태그, 의미번호>)
		 * @param positions `analyzed`의 각 형태소가 `form`내에서 차지하는 위치(시작/끝 지점, char16_t 단위). 생략 가능
		 * @param score 페널티 점수. 이에 대한 자세한 설명은 하단의 `addWord`함수의 note 참조.
		 * @param dialect 형태소 방언. 기본값은 표준어(Dialect::standard)이다.
		 * @exception kiwi::UnknownMorphemeException `analyzed`로 주어진 형태소 중 하나라도 존재하지 않는게 있는 경우 예외를 발생시킨다.
		 * @return 형태소열을 추가하는데 성공했으면 true, 동일한 형태소열이 존재하여 추가에 실패한 경우 false를 반환한다.
		 * @note 이 함수는 특정 문자열이 어떻게 분석되어야하는지 직접적으로 지정해줄 수 있다.
		 * 따라서 `addWord` 함수를 사용해도 오분석이 발생하는 경우, 이 함수를 통해 해당 사례들에 대해 정확한 분석 결과를 추가하면 원하는 분석 결과를 얻을 수 있다.
		 */
		bool addPreAnalyzedWord(const std::u16string& form,
			const std::vector<std::tuple<std::u16string, POSTag, uint8_t>>& analyzed,
			std::vector<std::pair<size_t, size_t>> positions = {},
			float score = 0, Dialect dialect = Dialect::standard
		);
		bool addPreAnalyzedWord(const char16_t* form,
			const std::vector<std::tuple<const char16_t*, POSTag, uint8_t>>& analyzed,
			std::vector<std::pair<size_t, size_t>> positions = {},
			float score = 0, Dialect dialect = Dialect::standard
		);

		/**
		 * @brief 규칙에 의해 변형된 형태소 목록을 생성하여 자동 추가한다.
		 *
		 * @param tag
		 * @param repl
		 * @param score
		 * @return 새로 추가된 변형된 형태소의 ID와 그 형태를 pair로 묶은 목록
		 */
		template<class Replacer>
		std::vector<std::pair<uint32_t, std::u16string>> addRule(POSTag tag, Replacer&& repl, float score = 0)
		{
			std::vector<std::pair<uint32_t, std::u16string>> ret;
			size_t formSize = forms.size();
			for (size_t i = 0; i < formSize; ++i)
			{
				auto& f = forms[i];
				const MorphemeRaw* m = nullptr;
				for (auto j : f.candidate)
				{
					if (morphemes[j].tag == tag)
					{
						m = &morphemes[j];
						break;
					}
				}
				if (!m || f.form.empty()) continue;
				std::u16string input = joinHangul(f.form);
				std::u16string output = repl(input);
				if (input == output) continue;
				size_t morphemeId = m->lmMorphemeId ? m->lmMorphemeId : (size_t)(m - morphemes.data());
				auto added = addWord(output, tag, score + (m->lmMorphemeId ? m->userScore : 0), morphemeId, 0);
				if (added.second)
				{
					ret.emplace_back(added.first, output);
				}
			}
			return ret;
		}

		/**
		 * @brief
		 *
		 * @param dictPath
		 * @return
		 */
		size_t loadDictionary(const std::string& dictPath);

		/**
		 * @brief 스트림에서 사용자 사전을 로딩한다.
		 *
		 * @param is 사전 파일 내용을 담은 입력 스트림
		 * @return 추가된 단어의 개수
		 */
		size_t loadDictionaryFromStream(std::istream& is);

		std::vector<WordInfo> extractWords(const U16MultipleReader& reader,
			size_t minCnt = 10, size_t maxWordLen = 10, float minScore = 0.25, float posThreshold = -3, bool lmFilter = true
		) const;

		std::vector<WordInfo> extractAddWords(const U16MultipleReader& reader,
			size_t minCnt = 10, size_t maxWordLen = 10, float minScore = 0.25, float posThreshold = -3, bool lmFilter = true
		);

		/**
		 * @brief 현재 단어 및 사전 설정을 기반으로 Kiwi 객체를 생성한다.
		 *
		 * @return 형태소 분석 준비가 완료된 Kiwi의 객체.
		 * @note 오타 교정은 분석할 때 AnalyzeOption::typoTransformer로 지정한다.
		 */
		Kiwi build() const
		{
			return buildImpl({}, 2.5f);
		}

		/**
		 * @brief 오타를 사전에 포함시켜 Kiwi 객체를 생성한다.
		 *
		 * @deprecated 오타 없이 build()로 생성하고, 분석할 때 AnalyzeOption::typoTransformer로 오타 교정기를 지정한다.
		 * 이 함수로 생성한 Kiwi는 AnalyzeOption::typoTransformer를 무시한다.
		 */
		[[deprecated("Build without typos and pass a PreparedTypoTransformer through AnalyzeOption::typoTransformer instead.")]]
		Kiwi build(const TypoTransformer& typos, float typoCostThreshold = 2.5f) const
		{
			return buildImpl(typos, typoCostThreshold);
		}

		[[deprecated("Build without typos and pass a PreparedTypoTransformer through AnalyzeOption::typoTransformer instead.")]]
		Kiwi build(DefaultTypoSet typos, float typoCostThreshold = 2.5f) const
		{
			return buildImpl(getDefaultTypoSet(typos), typoCostThreshold);
		}

		/** 오타를 사전에 포함시켜 Kiwi 객체를 생성한다. C API처럼 하위 호환을 위해 이 방식을 유지해야 하는 곳에서만 쓴다. */
		Kiwi buildImpl(const TypoTransformer& typos, float typoCostThreshold) const;

		void convertHSData(
			const std::vector<std::string>& inputPathes,
			const std::string& outputPath,
			const std::string& morphemeDefPath = {},
			size_t morphemeDefMinCnt = 0,
			bool generateOovDict = false,
			const std::vector<std::pair<std::pair<std::string, POSTag>, std::vector<std::pair<std::string, POSTag>>>>* transform = nullptr
		) const;

		void convertHSData(
			const std::vector<std::istream*>& inputs,
			const std::string& outputPath,
			const std::string& morphemeDefPath = {},
			size_t morphemeDefMinCnt = 0,
			bool generateOovDict = false,
			const std::vector<std::pair<std::pair<std::string, POSTag>, std::vector<std::pair<std::string, POSTag>>>>* transform = nullptr
		) const;

		using TokenFilter = std::function<bool(const std::u16string&, POSTag)>;

		HSDataset makeHSDataset(const std::vector<std::string>& inputPathes,
			size_t batchSize, size_t causalContextSize, size_t windowSize, size_t numWorkers,
			HSDatasetOption option = {},
			const TokenFilter& tokenFilter = {},
			const TokenFilter& windowFilter = {},
			double splitRatio = 0,
			bool separateDefaultMorpheme = false,
			const std::string& morphemeDefPath = {},
			size_t morphemeDefMinCnt = 0,
			const std::vector<std::pair<size_t, std::vector<uint32_t>>>& contextualMapper = {},
			HSDataset* splitDataset = nullptr,
			const std::vector<std::pair<std::pair<std::string, POSTag>, std::vector<std::pair<std::string, POSTag>>>>* transform = nullptr
		) const;

		/**
		 * @brief 생성형 형태소 분석 모델 학습용 데이터셋을 생성한다.
		 *
		 * @param tokenizer 문장 및 형태소열을 토큰화하는 데에 사용할 BpeTokenizer. 내부에 복사되어 보관된다.
		 * @param option 토큰열에 삽입될 특수 토큰(<|ToMorpheme|>, <|ToSurface|>, 품사 태그)의 ID
		 * @param batchSize 한 배치에 포함될 데이터의 개수
		 * @param maxSeqLength 한 데이터의 최대 길이. 이를 초과하는 문장은 데이터셋에서 제외된다.
		 * @param numWorkers 형태소 분석 및 토큰화에 사용할 스레드 개수. 0인 경우 별도의 스레드를 사용하지 않는다.
		 * @param typos 원문에 오타를 넣을 때 쓸 오타 규칙. `option.typoProb`가 0보다 큰 경우에만 쓰이며,
		 *              이때 비어있으면 안 된다. 예: `getDefaultTypoSet(DefaultTypoSet::basicTypoSetWithContinual)`
		 * @return 문장이 하나도 추가되지 않은 빈 GenerativeMADataset. `addSentence`로 문장을 추가한 뒤 사용한다.
		 */
		GenerativeMADataset makeGenerativeMADataset(
			const BpeTokenizer& tokenizer,
			const GenerativeMAOption& option,
			size_t batchSize,
			size_t maxSeqLength,
			size_t numWorkers = 0,
			const TypoTransformer& typos = {}
		) const;

		BuildOption getOptions() const { return options; }
		ModelType getModelType() const { return modelType; }

		static void buildMorphData(const std::string& morphemeDefPath, const std::string& outputPath, 
			size_t minCnt = 10,
			std::vector<size_t>* vocabMapOut = nullptr,
			const std::string& origMorphemeDefPath = "");
		void writeMorphemeDef(const std::string& morphemeDefPath) const;
	};
}
