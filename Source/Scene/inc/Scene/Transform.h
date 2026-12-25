#pragma once
#include "CommonDefines.h"
#include <Math/Math.h>

namespace YAPT
{
	typedef void(*TransformDirtyCallback)(void*);
	class Transform
	{
	public:
		Transform(TransformDirtyCallback dirtyCallback = nullptr, void* usrData = nullptr);
		~Transform();


		void setTranslation(const vec3& translation);
		void addTranslation(const vec3& translation);
		const vec3& getTranslation() const;

		void setScale(const vec3& scale);
		void addScale(const vec3& scale);
		const vec3& getScale() const;

		void setOrientation(const quat& orientation);
		void addOrientation(const quat& orientation);
		const quat& getOrientation() const;

		const mat4& getMatrixWS() const;

		vec3 right();
		vec3 up();
		vec3 forward();

		void lookAt(const vec3& position, const vec3& at, const vec3& up);

		bool isDirty() const { return m_dirty; }

		void setParent(Transform* parent);
		Transform* getParent() const { return m_parent; }

		void setDirtyCallback(TransformDirtyCallback dirtyCallback, void* usrData);
	private:
		void setDirty();
		void calculateMatrixOS(mat4& matOut) const;

		void addChild(Transform* c);
		void removeChild(Transform* c);
		void removeFromParentChain();

		mutable mat4 m_worldMatrix;

		TransformDirtyCallback m_dirtyCallback;
		void* m_usrData;

		//children form an intrusive doubly linked list, no allocations and no STL in the layout
		Transform* m_parent;
		Transform* m_firstChild;
		Transform* m_prevSibling;
		Transform* m_nextSibling;

		quat m_orientation;
		vec3 m_scale;
		vec3 m_translation;


		mutable bool m_dirty;
	};
}


#include <Scene/Transform.inl>
