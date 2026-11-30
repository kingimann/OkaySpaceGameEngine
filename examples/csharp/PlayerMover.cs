using UnityEngine;
using System.Collections;

// PlayerMover: W A S D (or a controller stick) move the ball; Space jumps (a coroutine).
public class PlayerMover : MonoBehaviour
{
    public float speed = 6f;
    public float jumpHeight = 2f;

    public int Jumps { get; private set; }
    private bool jumping;

    void Update()
    {
        var move = new Vector3(Input.GetAxis("Horizontal"), 0, Input.GetAxis("Vertical"));
        transform.Translate(move * speed * Time.deltaTime);
        if (Input.GetKeyDown(KeyCode.Space) && !jumping)
            StartCoroutine(Jump());
    }

    // A coroutine: it runs a little every frame until the jump is over.
    IEnumerator Jump()
    {
        jumping = true;
        Jumps++;
        float baseY = transform.position.y;
        float t = 0f;
        while (t < 1f)
        {
            t += Time.deltaTime * 2f;
            var p = transform.position;
            p.y = baseY + Mathf.Sin(Mathf.Min(t, 1f) * Mathf.PI) * jumpHeight;
            transform.position = p;
            yield return null;
        }
        jumping = false;
        Debug.Log($"Jump number {Jumps} done");
    }
}
