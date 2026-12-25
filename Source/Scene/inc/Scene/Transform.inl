
namespace YAPT
{
    

    inline Transform::Transform(TransformDirtyCallback dirtyCallback, void* usrData)
        :m_parent(nullptr),
        m_firstChild(nullptr),
        m_prevSibling(nullptr),
        m_nextSibling(nullptr),
        m_translation(0, 0, 0),
        m_scale(1, 1, 1),
        m_orientation(1.f, 0.f, 0.f, 0.f),
        m_dirty(true)
    {
        setDirtyCallback(dirtyCallback, usrData);
    }
    inline Transform::~Transform()
    {
        removeFromParentChain();
    }

    inline void Transform::setDirtyCallback(TransformDirtyCallback dirtyCallback, void* usrData)
    {
        m_dirtyCallback = dirtyCallback;
        m_usrData = usrData;
    }

    inline void Transform::setDirty()
    {
        if (!m_dirty)
        {
            if (m_dirtyCallback)
            {
                m_dirtyCallback(m_usrData);
            }
            for (Transform* child = m_firstChild; child != nullptr; child = child->m_nextSibling)
            {
                child->setDirty();
            }
        }
        m_dirty = true;
    }


    inline const mat4& Transform::getMatrixWS() const
    {
        if (m_dirty)
        {
            calculateMatrixOS(m_worldMatrix);

            if (m_parent != nullptr)
            {
                m_worldMatrix = m_parent->getMatrixWS() * m_worldMatrix;
            }

            m_dirty = false;
        }
        return m_worldMatrix;
    }

    inline void Transform::calculateMatrixOS(mat4& matOut) const
    {
        matOut = mat4(1.f);
        matOut[0][0] = m_scale.x;
        matOut[1][1] = m_scale.y;
        matOut[2][2] = m_scale.z;

        mat4 rotationMat = glm::mat4_cast(m_orientation);

        matOut = rotationMat * matOut;
        matOut[3][0] = m_translation.x;
        matOut[3][1] = m_translation.y;
        matOut[3][2] = m_translation.z;
    }

    inline void Transform::setTranslation(const vec3& v)
    {
        m_translation = v;
        setDirty();
    }
    inline void Transform::addTranslation(const vec3& v)
    {
        m_translation += v;
        setDirty();
    }

    inline const vec3& Transform::getTranslation() const
    {
        return m_translation;
    }

    inline void Transform::setScale(const vec3& scale)
    {
        m_scale = scale;
        setDirty();
    }
    inline void Transform::addScale(const vec3& scale)
    {
        m_scale *= scale;
        setDirty();
    }

    inline const vec3& Transform::getScale() const
    {
        return m_scale;
    }


    inline const quat& Transform::getOrientation() const
    {
        return m_orientation;
    }


    inline void Transform::setOrientation(const quat& orientation)
    {
        m_orientation = orientation;
        setDirty();
    }


    inline void  Transform::addOrientation(const quat& orientation)
    {
        m_orientation *= orientation;
        setDirty();
    }

    inline vec3 Transform::right()
    {
        return mat3(getMatrixWS()) * s_worldRight;
    }
    inline vec3 Transform::up()
    {
        return mat3(getMatrixWS()) * s_worldUp;
    }
    inline vec3 Transform::forward()
    {
        return mat3(getMatrixWS()) * s_worldForward;
    }

    inline void Transform::lookAt(const vec3& position, const vec3& at, const vec3& up)
    {
        mat4 m = glm::inverse(glm::lookAt(position, at, up));
        m_translation = position;
        m_orientation = glm::quat_cast(m);
        m_scale = vec3(1.0f, 1.0f, 1.0f);

        setDirty();
    }

    inline void Transform::setParent(Transform* parent)
    {
        if (parent == this)
        {
            parent = nullptr;
        }

        if (m_parent != nullptr)
        {
            m_parent->removeChild(this);
        }

        m_parent = parent;
        if (m_parent != nullptr)
        {
            m_parent->addChild(this);
        }

        setDirty();
    }

    inline void Transform::addChild(Transform* c)
    {
        c->m_prevSibling = nullptr;
        c->m_nextSibling = m_firstChild;
        if (m_firstChild != nullptr)
        {
            m_firstChild->m_prevSibling = c;
        }
        m_firstChild = c;
    }
    inline void Transform::removeChild(Transform* c)
    {
        if (c->m_prevSibling != nullptr)
        {
            c->m_prevSibling->m_nextSibling = c->m_nextSibling;
        }
        else
        {
            m_firstChild = c->m_nextSibling;
        }
        if (c->m_nextSibling != nullptr)
        {
            c->m_nextSibling->m_prevSibling = c->m_prevSibling;
        }
        c->m_prevSibling = nullptr;
        c->m_nextSibling = nullptr;
    }

    inline void Transform::removeFromParentChain()
    {
        if (m_parent != nullptr)
        {
            m_parent->removeChild(this);
        }

        while (m_firstChild != nullptr)
        {
            m_firstChild->setParent(m_parent);
        }
        m_parent = nullptr;
    }
}