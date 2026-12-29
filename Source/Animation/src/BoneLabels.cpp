#include <Animation/BoneLabels.h>
#include <Animation/CSkeleton.h>
#include <algorithm>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace YAPT
{
	namespace
	{
		//of rigs and exporters, they say nothing about the bone
		constexpr const char* PREFIXES[] = { "mixamorig", "armature", "skeleton", "skel", "rig", "def", "bip", "valve", "biped", "jnt", "joint", "bone", "bn", "b",
			"j", "c", "sk", "cc", "base", "character" };
		//a number after them belongs to them, as in Bip001
		constexpr const char* NUMBERED_PREFIXES[] = { "mixamorig", "bip" };

		struct RoleName
		{
			const char* name;
			BoneRole role;
		};

		constexpr RoleName CENTER_ROLES[] =
		{
			{ "hips", BoneRole::HIPS }, { "hip", BoneRole::HIPS }, { "pelvis", BoneRole::HIPS },
			{ "spine", BoneRole::SPINE }, { "spinelower", BoneRole::SPINE }, { "spineupper", BoneRole::SPINE }, { "chest", BoneRole::SPINE },
			{ "chestlower", BoneRole::SPINE }, { "chestupper", BoneRole::SPINE }, { "upperchest", BoneRole::SPINE }, { "torso", BoneRole::SPINE },
			{ "waist", BoneRole::SPINE }, { "abdomen", BoneRole::SPINE }, { "abdomenlower", BoneRole::SPINE }, { "abdomenupper", BoneRole::SPINE },
			{ "neck", BoneRole::NECK }, { "necklower", BoneRole::NECK }, { "neckupper", BoneRole::NECK }, { "necktwist", BoneRole::NECK },
			{ "head", BoneRole::HEAD }
		};

		constexpr RoleName SIDE_ROLES[] =
		{
			{ "shoulder", BoneRole::SHOULDER }, { "clavicle", BoneRole::SHOULDER }, { "collar", BoneRole::SHOULDER }, { "collarbone", BoneRole::SHOULDER },
			{ "arm", BoneRole::UPPER_ARM }, { "upperarm", BoneRole::UPPER_ARM }, { "uparm", BoneRole::UPPER_ARM }, { "shldr", BoneRole::UPPER_ARM },
			{ "shldrbend", BoneRole::UPPER_ARM },
			{ "forearm", BoneRole::FOREARM }, { "lowerarm", BoneRole::FOREARM }, { "lowarm", BoneRole::FOREARM }, { "elbow", BoneRole::FOREARM },
			{ "forearmbend", BoneRole::FOREARM },
			{ "hand", BoneRole::HAND }, { "wrist", BoneRole::HAND },
			{ "upleg", BoneRole::UPPER_LEG }, { "upperleg", BoneRole::UPPER_LEG }, { "thigh", BoneRole::UPPER_LEG }, { "thighbend", BoneRole::UPPER_LEG },
			{ "hip", BoneRole::UPPER_LEG },
			{ "leg", BoneRole::LOWER_LEG }, { "lowerleg", BoneRole::LOWER_LEG }, { "lowleg", BoneRole::LOWER_LEG }, { "calf", BoneRole::LOWER_LEG },
			{ "shin", BoneRole::LOWER_LEG }, { "knee", BoneRole::LOWER_LEG },
			{ "foot", BoneRole::FOOT }, { "ankle", BoneRole::FOOT },
			{ "toe", BoneRole::TOES }, { "toes", BoneRole::TOES }, { "toebase", BoneRole::TOES }, { "ball", BoneRole::TOES }
		};

		constexpr RoleName FINGERS[] =
		{
			{ "thumb", BoneRole::THUMB }, { "index", BoneRole::INDEX_FINGER }, { "middle", BoneRole::MIDDLE_FINGER }, { "ring", BoneRole::RING_FINGER },
			{ "pinky", BoneRole::LITTLE_FINGER }, { "little", BoneRole::LITTLE_FINGER }
		};
		constexpr const char* FINGER_PARTS[] = { "proximal", "intermediate", "distal" };

		template<size_t Count>
		bool contains(const char* const (&names)[Count], const std::string& name)
		{
			return std::any_of(names, names + Count, [&](const char* other) { return name == other; });
		}

		template<size_t Count>
		BoneRole findRole(const RoleName (&roles)[Count], const std::string& name)
		{
			for (const RoleName& role : roles)
			{
				if (name == role.name) return role.role;
			}
			return BoneRole::NONE;
		}

		bool isFinger(BoneRole role)
		{
			return role >= BoneRole::THUMB;
		}

		bool removePrefix(std::string& name, const char* prefix)
		{
			const size_t length = strlen(prefix);
			if (name.size() <= length || name.compare(0, length, prefix) != 0) return false;
			name.erase(0, length);
			return true;
		}

		//lower case words and numbers of a name, "mixamorig:LeftHandIndex1" gives left, hand, index, 1
		Vector<std::string> splitName(const std::string& name)
		{
			enum class Kind { SEPARATOR, DIGIT, LOWER, UPPER };
			const auto getKind = [&](size_t index)
			{
				const unsigned char c = index < name.size() ? name[index] : ' ';
				if (isdigit(c)) return Kind::DIGIT;
				if (isupper(c)) return Kind::UPPER;
				return islower(c) || c >= 0x80 ? Kind::LOWER : Kind::SEPARATOR;
			};

			Vector<std::string> words;
			Kind previous = Kind::SEPARATOR;
			for (size_t i = name.find_last_of(":|") + 1; i < name.size(); ++i)
			{
				const Kind kind = getKind(i);
				if (kind != Kind::SEPARATOR)
				{
					const bool isNewWord = previous == Kind::SEPARATOR || (previous == Kind::DIGIT) != (kind == Kind::DIGIT) ||
						(kind == Kind::UPPER && (previous == Kind::LOWER || getKind(i + 1) == Kind::LOWER));
					if (isNewWord) words.emplace_back();
					words.back() += kind == Kind::UPPER ? char(tolower(name[i])) : name[i];
				}
				previous = kind;
			}
			return words;
		}

		BoneLabel readName(const std::string& name)
		{
			BoneLabel label;
			std::string allWords;
			bool skipsNumber = false;
			for (const std::string& word : splitName(name))
			{
				allWords += word;
				const bool isNumber = isdigit((unsigned char)word[0]) != 0;
				if (isNumber)
				{
					if (!skipsNumber && label.number < 0) label.number = int(strtol(word.c_str(), nullptr, 10));
				}
				else if (label.side == BodySide::CENTER && (word == "left" || word == "l" || word == "lft"))
				{
					label.side = BodySide::LEFT;
				}
				else if (label.side == BodySide::CENTER && (word == "right" || word == "r" || word == "rgt"))
				{
					label.side = BodySide::RIGHT;
				}
				else if (!contains(PREFIXES, word))
				{
					label.name += word;
				}
				skipsNumber = contains(NUMBERED_PREFIXES, word);
			}

			if (label.side == BodySide::CENTER)
			{
				//without a separator or a capital letter after it
				label.side = removePrefix(label.name, "left") ? BodySide::LEFT : removePrefix(label.name, "right") ? BodySide::RIGHT : BodySide::CENTER;
			}
			if (label.name.empty())
			{
				label.name = allWords;
			}
			return label;
		}

		void findFinger(BoneLabel& label)
		{
			std::string name = label.name;
			int number = label.number;
			for (int i = 0; i < 3; ++i)
			{
				const size_t part = name.find(FINGER_PARTS[i]);
				if (part == std::string::npos) continue;
				name.erase(part);
				number = i + 1;
			}
			const size_t word = name.find("finger");
			if (word != std::string::npos) name.erase(word, strlen("finger"));
			removePrefix(name, "hand");

			BoneRole role = findRole(FINGERS, name);
			if (role == BoneRole::NONE && removePrefix(name, "f")) role = findRole(FINGERS, name);
			if (role == BoneRole::NONE) return;
			label.role = role;
			label.number = number < 0 ? 1 : number;
		}

		//the first one that fits, and all fitting ones below it
		template<typename Predicate>
		Vector<uint32_t> findChain(const CSkeleton& skeleton, const Vector<BoneLabel>& labels, const Predicate& fits)
		{
			Vector<uint32_t> chain;
			for (uint32_t bone = 0; bone < labels.size(); ++bone)
			{
				if (fits(labels[bone]) && (chain.empty() || isSameOrBelow(skeleton, bone, chain.back())))
				{
					chain.push_back(bone);
				}
			}
			return chain;
		}

		Vector<uint32_t> findChain(const CSkeleton& skeleton, const Vector<BoneLabel>& labels, BoneRole role, BodySide side = BodySide::CENTER)
		{
			return findChain(skeleton, labels, [=](const BoneLabel& label) { return label.role == role && label.side == side; });
		}

		//the bone above both, INVALID_BONE when one of them is missing or they have different roots
		uint32_t findCommonParent(const CSkeleton& skeleton, const Vector<uint32_t>& a, const Vector<uint32_t>& b)
		{
			if (a.empty() || b.empty()) return INVALID_BONE;
			uint32_t parent = skeleton.getParents()[a[0]];
			while (parent != INVALID_BONE && !isSameOrBelow(skeleton, b[0], parent)) parent = skeleton.getParents()[parent];
			return parent;
		}

		//When only one name is used for a whole limb, its bones are the parts of it in their order
		template<size_t Count>
		void labelLimb(const CSkeleton& skeleton, Vector<BoneLabel>& labels, BodySide side, const char* name, BoneRole missingRole, const BoneRole (&parts)[Count])
		{
			if (!findChain(skeleton, labels, missingRole, side).empty()) return;
			const Vector<uint32_t> chain = findChain(skeleton, labels, [&](const BoneLabel& label) { return label.side == side && label.name == name; });
			for (size_t i = 0; i < chain.size(); ++i)
			{
				labels[chain[i]].role = i < Count ? parts[i] : BoneRole::NONE;
			}
		}

		void removeRepeatedRoles(const CSkeleton& skeleton, Vector<BoneLabel>& labels)
		{
			for (size_t i = 0; i < labels.size(); ++i)
			{
				const BoneLabel& label = labels[i];
				const bool isChain = label.role == BoneRole::SPINE || label.role == BoneRole::NECK;
				for (size_t k = i + 1; label.role != BoneRole::NONE && k < labels.size(); ++k)
				{
					BoneLabel& other = labels[k];
					if (other.role != label.role || other.side != label.side || (isFinger(label.role) && other.number != label.number)) continue;
					if (!isChain || !isSameOrBelow(skeleton, uint32_t(k), uint32_t(i))) other.role = BoneRole::NONE;
				}
			}
		}
	}

	bool isSameOrBelow(const CSkeleton& skeleton, uint32_t bone, uint32_t ancestor)
	{
		//parents come first
		while (bone != INVALID_BONE && bone > ancestor) bone = skeleton.getParents()[bone];
		return bone == ancestor;
	}

	Vector<BoneLabel> labelBones(const CSkeleton& skeleton)
	{
		Vector<BoneLabel> labels;
		for (size_t i = 0; i < skeleton.getBoneCount(); ++i)
		{
			labels.push_back(readName(skeleton.getBoneName(i)));
			BoneLabel& label = labels.back();
			if (label.side == BodySide::CENTER)
			{
				label.role = findRole(CENTER_ROLES, label.name);
			}
			else
			{
				label.role = findRole(SIDE_ROLES, label.name);
				if (label.role == BoneRole::NONE) findFinger(label);
			}
		}

		for (BodySide side : { BodySide::LEFT, BodySide::RIGHT })
		{
			labelLimb(skeleton, labels, side, "leg", BoneRole::UPPER_LEG, { BoneRole::UPPER_LEG, BoneRole::LOWER_LEG, BoneRole::FOOT, BoneRole::TOES });
			labelLimb(skeleton, labels, side, "arm", BoneRole::FOREARM, { BoneRole::UPPER_ARM, BoneRole::FOREARM, BoneRole::HAND });
			//some rigs name the joints: shoulder, elbow, wrist
			const Vector<uint32_t> shoulders = findChain(skeleton, labels, BoneRole::SHOULDER, side);
			if (!shoulders.empty() && findChain(skeleton, labels, BoneRole::UPPER_ARM, side).empty())
			{
				labels[shoulders.back()].role = BoneRole::UPPER_ARM;
			}
			const Vector<uint32_t> feet = findChain(skeleton, labels, BoneRole::FOOT, side);
			if (feet.size() > 1 && findChain(skeleton, labels, BoneRole::TOES, side).empty())
			{
				labels[feet[1]].role = BoneRole::TOES;
			}
		}

		if (findChain(skeleton, labels, BoneRole::HIPS).empty())
		{
			const uint32_t hips = findCommonParent(skeleton, findChain(skeleton, labels, BoneRole::UPPER_LEG, BodySide::LEFT), findChain(skeleton, labels, BoneRole::UPPER_LEG, BodySide::RIGHT));
			if (hips != INVALID_BONE) labels[hips].role = BoneRole::HIPS;
		}
		if (findChain(skeleton, labels, BoneRole::HEAD).empty())
		{
			if (findChain(skeleton, labels, BoneRole::NECK).empty())
			{
				//a spine that goes on above the arms
				const uint32_t chest = findCommonParent(skeleton, findChain(skeleton, labels, BoneRole::UPPER_ARM, BodySide::LEFT), findChain(skeleton, labels, BoneRole::UPPER_ARM, BodySide::RIGHT));
				for (uint32_t bone : findChain(skeleton, labels, BoneRole::SPINE))
				{
					if (chest != INVALID_BONE && bone != chest && isSameOrBelow(skeleton, bone, chest)) labels[bone].role = BoneRole::NECK;
				}
			}
			const Vector<uint32_t> neck = findChain(skeleton, labels, BoneRole::NECK);
			if (neck.size() > 1) labels[neck.back()].role = BoneRole::HEAD;
		}

		removeRepeatedRoles(skeleton, labels);
		return labels;
	}
}
